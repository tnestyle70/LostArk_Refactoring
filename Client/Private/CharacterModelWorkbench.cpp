#include "imgui.h"
#include "Client_StdDefines.h"
#include "CharacterModelWorkbench.h"
#include "ActorCatalog.h"
#include "Animation.h"
#include "AnimationPreviewAssets.h"
#include "BinaryAsset/WModelDecoder.h"
#include "RuntimeAssetRoot.h"
#include "Loading_CharacterEffectCue.h"
#include "AnimationTargetService.h"
#include "CharacterPreviewPanel.h"
#include "CharacterActionCombatDocument.h"
#include "EffectAuthoringSequencer.h"
#include "EffectEditingSession.h"
#include "Model.h"
#include "ProjectDataRoot.h"
#include <io.h>
#include <locale>

NS_BEGIN(Client)

using Json = DATA_JSON_VALUE;
// 대표 호출 위치 · CCharacterModelWorkbench::Select (반환값을 name에 저장)
// key로 지정한 JSON 값을 문자열 형식으로 읽는다.
static string Text(const Json& value, const char* key)
{
	const auto* field = value.Find(key);

	return field && field->Is_String() ? field->Get_String() : string{};
}
// 대표 호출 위치 · CCharacterModelWorkbench::Select
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
static uint32_t Number(const Json& value, const char* key)
{
	const auto* field = value.Find(key);

	// 판단 1. field의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!field || !field->Is_Number() || !std::isfinite(field->Get_Number()) || field->Get_Number() < 0.0 ||
		field->Get_Number() > UINT32_MAX || std::floor(field->Get_Number()) != field->Get_Number())
	{
		throw runtime_error(string("Invalid unsigned integer: ") + key);
	}

	return static_cast<uint32_t>(field->Get_Number());
}
// 호출 위치 · ValidateFlightWindow
// key로 지정한 JSON 값을 배열 형식으로 읽는다.
static const Json::ARRAY& Array(const Json& value, const char* key)
{
	const auto* field = value.Find(key);

	if (!field || !field->Is_Array())
	{
		throw runtime_error(string("Missing array: ") + key);
	}

	return field->Get_Array();
}
// 대표 호출 위치 · CCharacterModelWorkbench::Save_Product
// JSON 필드를 replacement로 교체한다.
static void Set(Json& value, const char* key, Json replacement)
{
	// 판단 1. 새 키만 삽입 순서 끝에 추가하므로 다른 필드 순서는 유지된다.
	auto fields = value.Get_Object();
	auto order = value.Get_ObjectInsertionOrder();

	if (!fields.contains(key))
	{
		order.push_back(key);
	}

	fields[key] = std::move(replacement);
	value = Json::Object(std::move(fields), std::move(order));
}
// 대표 호출 위치 · Commit (반환값을 text에 저장)
// 로캘에 따른 숫자 표기 차이를 없애고 정해 둔 정밀도로 합성 정보를 저장 문자열로 기록한다.
static string Serialize(const Json& value)
{
	// 판단 1. 배열의 첫 값 앞에는 구분자를 쓰지 않는다. 다음 값부터 쉼표를 넣어 원소 수와 무관하게 같은 JSON 문법으로 읽힌다.
	ostringstream out;
	out.imbue(std::locale::classic());
	out.precision(17);

	const auto write = [&](const auto& self, const Json& item) -> void
	{
		switch (item.Get_Type())
		{
		case DATA_JSON_TYPE::NULL_VALUE:
			out << "null";
			break;
		case DATA_JSON_TYPE::BOOLEAN:
			out << (item.Get_Boolean() ? "true" : "false");
			break;
		case DATA_JSON_TYPE::NUMBER:
			out << item.Get_Number();
			break;
		case DATA_JSON_TYPE::STRING:
			out << '"' << CDataJson::Escape(item.Get_String()) << '"';
			break;
		case DATA_JSON_TYPE::ARRAY:
			out << '[';
			for (size_t i = 0; i < item.Get_Array().size(); ++i)
			{
				if (i)
				{
					out << ',';
				}

				self(self, item.Get_Array()[i]);
			}
			out << ']';
			break;
		case DATA_JSON_TYPE::OBJECT:
			out << '{';
			{
				bool first = true;

				for (const auto& [key, child] : item.Get_Object())
				{
					if (!first)
					{
						out << ',';
					}

					first = false;
					out << '"' << CDataJson::Escape(key) << "\":";
					self(self, child);
				}
			}
			out << '}';
			break;
		}
	};

	write(write, value);
	out << '\n';

	return out.str();
}
// 대표 호출 위치 · Commit
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool Read(const std::filesystem::path& path, string& bytes, Json& document, string& status)
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Cannot read Product owner: " + path.string();
		return false;
	}

	bytes.assign(std::istreambuf_iterator<char>(input), {});

	return !input.bad() && CDataJson::Parse(bytes, document, status) && document.Is_Object();
}
// 대표 호출 위치 · CCharacterModelWorkbench::Save_Product
// temp에 준비한 파일을 path 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
static bool Commit(const std::filesystem::path& path, const string& baseline, const Json& document, string& status)
{
	const auto text = Serialize(document);
	Json parsed;

	if (!CDataJson::Parse(text, parsed, status) || Serialize(parsed) != text)
	{
		return false;
	}

	const auto lockPath = path.wstring() + L".writer.lock";
	HANDLE handle =
		CreateFileW(lockPath.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (handle == INVALID_HANDLE_VALUE)
	{
		status = "Another writer owns this Product document; sequence preserved";
		return false;
	}

	// 캐릭터 모델 편집기가 저장 기준본을 대조하고 임시 파일을 쓰는 동안 잠금 핸들을 유지한다. 조기 반환 시에도 소멸자가 닫는다.
	struct Guard
	{
		HANDLE handle;
		~Guard()
		{
			CloseHandle(handle);
		}
	} guard{handle};
	string current;
	Json currentDocument;

	// 판단 1. Read도 currentDocument를 사용하므로 먼저 Read의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read(path, current, currentDocument, status) || current != baseline)
	{
		status = "Product document changed during Save; sequence preserved";
		return false;
	}

	const auto temp =
		path.wstring() + L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
	FILE* file = nullptr;

	if (_wfopen_s(&file, temp.c_str(), L"wb") || !file)
	{
		status = "Cannot stage Product changes";
		return false;
	}

	const bool wrote = fwrite(text.data(), 1u, text.size(), file) == text.size();
	const bool flushed = fflush(file) == 0 && _commit(_fileno(file)) == 0;
	const bool closed = fclose(file) == 0;
	error_code error;
	string staged;
	Json stage;

	if (!wrote || !flushed || !closed || !Read(temp, staged, stage, status) || staged != text ||
		!Read(path, current, currentDocument, status) || current != baseline ||
		!CopyFileW(path.c_str(), (path.wstring() + L".previous").c_str(), FALSE) ||
		!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		std::filesystem::remove(temp, error);
		status = "Product atomic save/freshness check failed; prior document preserved";
		return false;
	}

	return true;
}
// 대표 호출 위치 · CCharacterModelWorkbench::Select (반환값을 hasFlightWindow에 저장)
// action에서 "flightWindow" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
static bool Read_FlightWindow(const Json& action, array<float, 3>& window)
{
	const auto* value = action.Find("flightWindow");

	// 판단 1. value의 멤버 Is_Object에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!value)
	{
		return false;
	}

	// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!value->Is_Object() || value->Get_Object().size() != 3u)
	{
		throw runtime_error("Invalid flight window fields");
	}

	const char* names[] = {"loopStartSeconds", "loopEndSeconds", "landingStartSeconds"};

	for (size_t i = 0; i < window.size(); ++i)
	{
		const auto* field = value->Find(names[i]);

		// 판단 3. field의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!field || !field->Is_Number() || !std::isfinite(field->Get_Number()))
		{
			throw runtime_error("Invalid flight window time");
		}

		window[i] = static_cast<float>(field->Get_Number());
	}

	return true;
}
// 대표 호출 위치 · CCharacterModelWorkbench::Select
// action에서 "inputSlot", "vehicleClips" 필드를 찾아 스키마 조건을 검사한다.
static float ValidateFlightWindow(uint32_t vehicleId, const Json& action, const array<float, 3>& window)
{
	if (vehicleId != 9523u || Text(action, "inputSlot") != "E" || !std::isfinite(window[0]) ||
		!std::isfinite(window[1]) || !std::isfinite(window[2]) || window[0] <= 0.f || window[1] <= window[0] ||
		window[2] < window[1] || window[2] > 60.f)
	{
		throw runtime_error("Flight requires 0 < loop start < loop end <= landing start < clip end");
	}

	const auto& names = Array(action, "vehicleClips");

	if (names.size() != 1u || !names.front().Is_String())
	{
		throw runtime_error("Flight logic requires one source animation clip");
	}

	const auto* vehicle = CActorCatalog::Find_Vehicle(vehicleId);
	vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> clips;
	string status;

	if (!vehicle || !Engine::CWModelDecoder::Read_AnimationCatalog(
						CRuntimeAssetRoot::Resolve(vehicle->modelAssetId),
						clips,
						status))
	{
		throw runtime_error("Cannot validate flight animation: " + status);
	}

	const auto clip = std::find_if(
		clips.begin(),
		clips.end(),
		[&](const auto& value)
		{
			return value.name == names.front().Get_String();
		});

	// 판단 1. clip->durationTicks가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (clip == clips.end() || !std::isfinite(clip->durationTicks) || !std::isfinite(clip->ticksPerSecond) ||
		clip->ticksPerSecond <= 0.f)
	{
		throw runtime_error("Flight animation timing is unavailable");
	}

	const float seconds = clip->durationTicks / clip->ticksPerSecond;

	if (!std::isfinite(seconds) || seconds <= window[2])
	{
		throw runtime_error("Landing start must precede the installed animation's end");
	}

	return seconds;
}
// 대표 호출 위치 · CCharacterModelWorkbench::Save_Product
// Json::Object에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
static Json FlightWindowJson(const array<float, 3>& window)
{
	return Json::Object(
		{{"loopStartSeconds", Json::Number(window[0])},
		 {"loopEndSeconds", Json::Number(window[1])},
		 {"landingStartSeconds", Json::Number(window[2])}});
}
// 호출 위치 · CCharacterModelWorkbench::Refresh_Monsters (clip에 clip.name 전달)
// 입력 바이트를 현재 해시 값과 XOR한 뒤 FNV 소수를 곱해 다음 바이트에 이어 쓸 해시 상태를 갱신한다.
static string MonsterClipKey(const string& clip)
{
	// Keep the source clip identity stable across refreshes and below the
	// existing 80-byte sequence ID limit, including truncated-name suffixes.
	uint64_t hash = 14695981039346656037ull;

	for (const unsigned char value : clip)
	{
		hash ^= value;
		hash *= 1099511628211ull;
	}

	ostringstream text;
	text << std::hex << hash;

	return text.str();
}
// 호출 위치 · CCharacterModelWorkbench::Save_Product
// 큐의 부착 슬롯과 로컬 변환을 검사해 루트에 단위 변환으로 연결된 상태인지 확인한다.
static bool IdentityTransform(const ANIMATION_EFFECT_CUE& cue)
{
	const auto& t = cue.LocalTransform;

	return cue.strAnchorSlotId == "root" && t.vPosition.x == 0.f && t.vPosition.y == 0.f && t.vPosition.z == 0.f &&
		   t.vRotationDegrees.x == 0.f && t.vRotationDegrees.y == 0.f && t.vRotationDegrees.z == 0.f &&
		   t.vScale.x == 1.f && t.vScale.y == 1.f && t.vScale.z == 1.f;
}
// 호출 위치 · CCharacterModelWorkbench::Select
// 입력 JSON 값을 숫자 형식으로 읽는다.
static float3_t Vector(const Json& value, const char* name)
{
	const auto& fields = Array(value, name);

	if (fields.size() != 3u)
	{
		throw runtime_error(string("Invalid cue vector: ") + name);
	}

	float3_t result{};
	float* components[] = {&result.x, &result.y, &result.z};

	for (size_t index = 0; index < 3u; ++index)
	{
		// 판단 1. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if (!fields[index].Is_Number() || !std::isfinite(fields[index].Get_Number()) ||
			std::abs(fields[index].Get_Number()) > 100000.0)
		{
			throw runtime_error(string("Invalid cue vector: ") + name);
		}

		*components[index] = static_cast<float>(fields[index].Get_Number());
	}

	return result;
}
// 호출 위치 · CCharacterModelWorkbench::Save_Product (value에 cue.LocalTransform.vPosition 전달)
// Json::Array에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
static Json Vector(const float3_t& value)
{
	return Json::Array({Json::Number(value.x), Json::Number(value.y), Json::Number(value.z)});
}

// 모델 워크벤치가 사용할 미리보기 패널과 시퀀서의 shared_ptr를 받아 두 편집 화면이 같은 대상을 사용하게 한다.
// 생성 위치 · CCharacterActionWorkbench::CCharacterActionWorkbench(CharacterActionWorkbench.cpp)에서 이 형식의 소유 객체를 생성한다.
CCharacterModelWorkbench::CCharacterModelWorkbench(
	shared_ptr<CCharacterPreviewPanel> panel, shared_ptr<CEffectAuthoringSequencer> sequencer)
	: m_Panel(std::move(panel)), m_Sequencer(std::move(sequencer))
{
}

// 직접 호출 · CCharacterActionWorkbench::Render_Actions(CharacterActionWorkbench.cpp)
// 화면의 “Refresh interaction catalogs” 항목의 입력 분기에서 Refresh를 호출해 편집 명령을 적용한다.
bool CCharacterModelWorkbench::Render_Actions(const bool locked)
{
	if (!m_Loaded)
	{
		Refresh();
	}

	if (!ImGui::CollapsingHeader("Clown / interaction / mount actions", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return false;
	}

	ImGui::BeginDisabled(locked);

	// 판단 1. ‘Refresh interaction catalogs’에 선택 입력이 들어온 프레임에만 Refresh을 호출한다.
	if (ImGui::SmallButton("Refresh interaction catalogs"))
	{
		Refresh();
	}

	bool selected = false;
	set<string> categories;

	for (const auto& action : m_Actions)
	{
		categories.insert(action.category);
	}

	for (const auto& category : categories)
	{
		if (ImGui::TreeNode(category.c_str()))
		{
			for (const auto& action : m_Actions)
			{
				if (action.category == category &&
					ImGui::Selectable((action.label + "##" + action.id).c_str(), m_Selected.id == action.id))
				{
					selected = Select(action);
				}
			}

			ImGui::TreePop();
		}
	}

	ImGui::EndDisabled();

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}

	return selected;
}

// 직접 호출 · CCharacterActionWorkbench::Render_Actions(CharacterActionWorkbench.cpp)
// 화면의 “Refresh monster clips / colliders” 항목의 입력 분기에서 Refresh_Monsters를 호출해 편집 명령을 적용한다.
bool CCharacterModelWorkbench::Render_MonsterActions(const bool locked)
{
	if (!ImGui::CollapsingHeader("Monster", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return false;
	}

	if (!m_MonstersLoaded)
	{
		Refresh_Monsters();
	}

	ImGui::BeginDisabled(locked);

	// 판단 1. ‘Refresh monster clips / colliders’에 선택 입력이 들어온 프레임에만 Refresh_Monsters을 호출한다.
	if (ImGui::SmallButton("Refresh monster clips / colliders"))
	{
		Refresh_Monsters();
	}

	bool selected = false;
	set<string> categories;

	for (const auto& action : m_MonsterActions)
	{
		categories.insert(action.category);
	}

	for (const auto& category : categories)
	{
		if (ImGui::TreeNode(category.c_str()))
		{
			for (const auto& action : m_MonsterActions)
			{
				if (action.category == category &&
					ImGui::Selectable((action.label + "##" + action.id).c_str(), m_Selected.id == action.id))
				{
					selected = Select_Monster(action);
				}
			}

			ImGui::TreePop();
		}
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped("%s", m_MonsterStatus.c_str());

	return selected;
}

// 직접 호출 · CCharacterActionWorkbench::Render_WorkbenchPane(CharacterActionWorkbench.cpp)
// 화면의 “Restore selected actor” 항목의 입력 분기에서 Is_Dirty를 호출해 편집 명령을 적용한다.
void CCharacterModelWorkbench::Render(const COMPOSITION_WORKBENCH_PANE pane)
{
	if (!m_Sequencer || m_Selected.id.empty())
	{
		ImGui::TextDisabled("Select a clown, mount or monster action.");
		return;
	}

	m_Sequencer->Set_WorkbenchSaveCallback(
		[this]()
		{
			return Save_Composition();
		});

	switch (pane)
	{
	case COMPOSITION_WORKBENCH_PANE::SEQUENCER:
		m_Sequencer->Render_Sequencer("Character model sequence", false, true);
		break;
	case COMPOSITION_WORKBENCH_PANE::RESOURCES:
		m_Sequencer->Render_WorkbenchResources();
		break;
	case COMPOSITION_WORKBENCH_PANE::DETAILS:
		ImGui::TextWrapped("%s / %s", m_Selected.category.c_str(), m_Selected.label.c_str());
		Render_FlightLogic();
		if (m_Selected.monsterArchetype.empty())
		{
			if (ImGui::Button(m_Selected.sourceAction ? "Save Source Action" : "Save Product Binding"))
			{
				Save_Composition();
			}
		}
		else
		{
			ImGui::TextWrapped(
				"MonsterProfiles owns gameplay dimensions and timing. Save Effect Sequence stores only this preview arrangement.");
		}
		if (m_Selected.locomotion)
		{
			ImGui::TextWrapped(
				"Ambient rows preview the mount lifetime owner. Save Product Binding changes this animation only; edit Ambient / while mounted to save its Effects.");
		}
		if (m_Selected.lifetime)
		{
			ImGui::TextWrapped(
				"Ambient ends with riding; Mount spawn plays once. This view uses the idle pose and ends ambient with the preview. Save Product Binding stores the lifetime cues.");
		}
		ImGui::TextWrapped("%s", m_Status.c_str());
		m_Sequencer->Render_WorkbenchDetail();
		break;
	case COMPOSITION_WORKBENCH_PANE::TOOLBAR:
	case COMPOSITION_WORKBENCH_PANE::PREVIEW:
		ImGui::TextWrapped("%s", m_Selected.asset.c_str());
		// 판단 1. ‘Restore selected actor’에 선택 입력이 들어온 프레임에만 m_Panel->Set_SessionLock을 호출한다.
		if ((!m_Panel->Is_PreviewActive() || CAnimationTargetService::Resolve_AssetName() != m_Selected.asset) &&
			ImGui::Button("Restore selected actor"))
		{
			const bool dirty = Is_Dirty();

			m_Panel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::CHARACTER_ACTION_WORKBENCH, false, {});

			if (m_Panel->Select_TargetAsset(m_Selected.asset))
			{
				m_Sequencer->Rebind_CharacterModel(m_Status);
			}
			else
			{
				m_Status = m_Panel->Get_Status();
			}

			m_Panel->Set_SessionLock(
				CHARACTER_PREVIEW_LOCK_OWNER::CHARACTER_ACTION_WORKBENCH,
				dirty,
				"Save the Character action draft before changing its preview model.");
		}
		if (ImGui::Button("Preview Play"))
		{
			m_Sequencer->Play();
		}
		ImGui::SameLine();
		if (ImGui::Button("Stop Preview"))
		{
			m_Sequencer->Stop();
		}
		ImGui::TextWrapped("%s", m_Sequencer->Status().c_str());
		break;
	default:
		break;
	}
}

// 비행 설정에 변경이 있거나 선택한 모델의 시퀀서가 수정됐다면 모델 워크벤치에 미저장 변경이 있다고 반환한다.
bool CCharacterModelWorkbench::Is_Dirty() const
{
	return m_FlightDirty || (!m_Selected.id.empty() && m_Sequencer && m_Sequencer->Is_Dirty());
}

// actions의 내용을 m_Actions로 이동해 보관한다. CActorCatalog가 관리하는 상태의 조회를 Get_Vehicles에 맡긴다.
bool CCharacterModelWorkbench::Refresh()
{
	try
	{
		vector<ACTION> actions;

		// 판단 1. actions에 넣을 값은 CActorCatalog::Get_Vehicles()의 각 항목에서 가져온다.
		for (const auto& vehicle : CActorCatalog::Get_Vehicles())
		{
			// 판단 1-1. 이번 순회의 시각 기준은 "supported"이다. vehicle.runtimeStatus 값이 다르면 이 항목을 건너뛴다.
			if (vehicle.runtimeStatus != "supported")
			{
				continue;
			}

			const string id = "vehicle." + std::to_string(vehicle.vehicleId);
			const string asset = "Vehicle_" + std::to_string(vehicle.vehicleId);
			const string category = "Mounts / " + vehicle.archetypeId;
			actions.push_back(
				{id + ".idle", category, "Idle", asset, "vehicleIdleClip", vehicle.vehicleId, 0u, 0u, true});
			actions.push_back(
				{id + ".run", category, "Run / flight", asset, "vehicleRunClip", vehicle.vehicleId, 0u, 0u, true});

			// 판단 1-2. actions에 넣을 값은 vehicle.skills의 각 항목에서 가져온다.
			for (const auto& skill : vehicle.skills)
			{
				actions.push_back(
					{id + ".skill." + std::to_string(skill.skillId),
					 category,
					 skill.inputSlot + " | " + std::to_string(skill.skillId),
					 asset,
					 {},
					 vehicle.vehicleId,
					 skill.skillId});
			}

			Json vehicleDocument;
			string vehicleBytes, vehicleStatus;
			ACTION vehicleOwner;
			vehicleOwner.vehicleId = vehicle.vehicleId;

			if (Read(Owner_Path(vehicleOwner), vehicleBytes, vehicleDocument, vehicleStatus))
			{
				for (const auto& value : Array(vehicleDocument, "vehicles"))
				{
					if (Number(value, "vehicleId") == vehicle.vehicleId)
					{
						for (const char* kind : {"ambientEffectCues", "mountEffectCues"})
						{
							if (const auto* rows = value.Find(kind);
								rows && rows->Is_Array() && !rows->Get_Array().empty())
							{
								ACTION lifetime;
								lifetime.id = id + "." + kind;
								lifetime.asset = asset;
								lifetime.category = category + " / Mount effects";
								lifetime.mode = kind;
								lifetime.label = string(kind) == "ambientEffectCues"
													 ? "Ambient / while mounted"
													 : "Mount spawn / idle pose preview";
								lifetime.vehicleId = vehicle.vehicleId;
								lifetime.lifetime = true;
								actions.push_back(std::move(lifetime));
							}
						}
					}
				}
			}

			ACTION external;
			external.asset = asset;
			external.vehicleId = vehicle.vehicleId;
			external.sourceAction = true;
			Json source;
			string sourceBytes, sourceStatus;

			if (Read(Owner_Path(external), sourceBytes, source, sourceStatus))
			{
				if (Text(source, "schema") != "lostark.model-action-catalog" || Number(source, "formatVersion") != 1u ||
					Text(source, "assetName") != asset || Text(source, "soundOwner") != "Vehicle")
				{
					throw runtime_error("Invalid model action catalog identity for " + asset);
				}

				set<string> sourceIds;

				for (const auto& row : Array(source, "actions"))
				{
					ACTION entry = external;
					entry.mode = Text(row, "actionId");

					// 판단 1-3. sourceIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
					if (entry.mode.empty() || !sourceIds.insert(entry.mode).second)
					{
						throw runtime_error("Duplicate source action ID");
					}

					entry.id = id + ".source." + entry.mode;
					entry.label = Text(row, "label");
					entry.category = category + " / " + Text(row, "category");
					actions.push_back(std::move(entry));
				}
			}
		}

		const char* owners[] = {
			"MN_RPCZ_00-1",
			"LanceMaster",
			"GunSlinger",
			"Slayer",
			"Artist",
			"DimensionMaster",
			"Warlord",
			"GuardianKnight"};

		for (const char* owner : owners)
		{
			ACTION base;
			base.asset = owner;
			Json document;
			string bytes, status;

			if (!Read(Owner_Path(base), bytes, document, status))
			{
				continue;
			}

			for (const auto& mode : Array(document, "modes"))
			{
				base.mode = Text(mode, "mode");
				base.category = base.asset == "MN_RPCZ_00-1" ? "Clown / " + base.mode : base.asset + " / " + base.mode;

				const auto& skills = Array(mode, "skills");

				for (size_t index = 0; index < skills.size(); ++index)
				{
					ACTION action = base;
					action.modeSlot = static_cast<uint32_t>(index);
					action.id = "character." + action.asset + "." + action.mode + "." + std::to_string(index);
					static const char* slots[] = {"Q", "W", "E", "R"};
					const char* input =
						action.mode == "MAZE" ? (index == 0u ? "Q" : "LMB") : slots[(std::min)(index, size_t{3u})];

					action.label = input + string(" | ") + Text(skills[index], "clip");
					actions.push_back(std::move(action));
				}
			}
		}

		m_Actions = std::move(actions);
		m_Loaded = true;
		return true;
	}
	catch (const exception& error)
	{
		m_Status = error.what();
		return false;
	}
}

// Is_Dirty 검사를 통과한 경우 false를 반환한다. action 값을 m_Selected에 기록한다. 입력 action와 root를 Find_Action에 전달한다.
bool CCharacterModelWorkbench::Select(const ACTION& action)
{
	try
	{
		if (Is_Dirty())
		{
			m_Status = "Save this model sequence before switching actions";
			return false;
		}

		Json root;
		string bytes;

		if (!Read(Owner_Path(action), bytes, root, m_Status))
		{
			return false;
		}

		const auto* source = Find_Action(root, action);

		// 판단 1. source의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!source)
		{
			m_Status = "Product action is missing";
			return false;
		}

		const Json baseline = *source;
		array<float, 3> flightWindow{};
		const bool hasFlightWindow = Read_FlightWindow(baseline, flightWindow);
		const float flightSeconds =
			hasFlightWindow ? ValidateFlightWindow(action.vehicleId, baseline, flightWindow) : 0.f;
		ANIMATION_SKILL_BINDING binding;
		binding.iSkillId = action.skillId;
		binding.Stages.push_back({});
		ANIMATION_EFFECT_CUE_DOCUMENT cues;
		cues.strAnimationAssetId = action.asset;
		ANIMATION_EFFECT_CUE_DOCUMENT externalCues;
		externalCues.strAnimationAssetId = action.asset;

		const Json* vehicleOwner = nullptr;

		if (action.vehicleId && !action.sourceAction)
		{
			for (const auto& value : Array(root, "vehicles"))
			{
				if (Number(value, "vehicleId") == action.vehicleId)
				{
					vehicleOwner = &value;
				}
			}
		}

		const auto appendLifetime =
			[&](const Json& rows, const string& clip, bool ambient, ANIMATION_EFFECT_CUE_DOCUMENT& target)
		{
			if (!rows.Is_Array())
			{
				throw runtime_error("Invalid mount lifetime cue array");
			}

			// 판단 2. target.Cues에 넣을 값은 rows.Get_Array()의 각 항목에서 가져온다.
			for (const auto& value : rows.Get_Array())
			{
				ANIMATION_EFFECT_CUE cue;
				cue.strClipName = clip;
				cue.strEffectAssetId = Text(value, "effectAssetId");
				cue.iStartMs = Number(value, "startMs");
				cue.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
				cue.eStopPolicy = ambient ? EFFECT_STOP_POLICY::CUE_END : EFFECT_STOP_POLICY::NATURAL;
				target.Cues.push_back(std::move(cue));
			}
		};
		auto& clips = binding.Stages.front().Clips;

		if (action.lifetime)
		{
			if (!vehicleOwner)
			{
				throw runtime_error("Mount lifetime owner is missing");
			}

			const string name = Text(*vehicleOwner, "vehicleIdleClip");
			clips.push_back({name, 0u, 1.f, 0u, CEffectEditingSession::New_Id("vehicle.lifetime.clip.")});
			appendLifetime(*source, name, action.mode == "ambientEffectCues", cues);
		}
		else if (action.vehicleId && !action.locomotion)
		{
			for (const auto& clip : Array(*source, action.sourceAction ? "clips" : "vehicleClips"))
			{
				if (action.sourceAction)
				{
					const auto* rate = clip.Find("playRate");

					if (!rate || !rate->Is_Number())
					{
						throw runtime_error("Invalid source action rate");
					}

					clips.push_back(
						{Text(clip, "clip"),
						 Number(clip, "playMs"),
						 static_cast<float>(rate->Get_Number()),
						 Number(clip, "sourceStartMs"),
						 CEffectEditingSession::New_Id("vehicle.clip.")});
				}
				else
				{
					if (!clip.Is_String())
					{
						throw runtime_error("Invalid mount clip");
					}

					clips.push_back({clip.Get_String(), 0u, 1.f, 0u, CEffectEditingSession::New_Id("vehicle.clip.")});
				}
			}

			if (const auto* effects = source->Find("effectCues"))
			{
				for (const auto& value : effects->Get_Array())
				{
					const auto index = Number(value, "clipIndex");

					if (index >= clips.size())
					{
						throw runtime_error("Mount effect clip index is invalid");
					}

					ANIMATION_EFFECT_CUE cue;
					cue.strClipName = clips[index].strClipName;
					cue.strEffectAssetId = Text(value, "effectAssetId");
					cue.iStartMs = Number(value, "startMs");
					cue.eFollowPolicy = Text(value, "followPolicy") == "SNAPSHOT" ? EFFECT_FOLLOW_POLICY::SNAPSHOT
																				  : EFFECT_FOLLOW_POLICY::FOLLOW;
					cue.eStopPolicy = Text(value, "stopPolicy") == "CUE_END" ? EFFECT_STOP_POLICY::CUE_END
																			 : EFFECT_STOP_POLICY::NATURAL;
					cues.Cues.push_back(std::move(cue));
				}
			}

			if (const auto* sounds = source->Find("soundCues"))
			{
				for (const auto& value : sounds->Get_Array())
				{
					const auto index = Number(value, "clipIndex");

					if (index >= clips.size())
					{
						throw runtime_error("Mount sound clip index is invalid");
					}

					cues.Sounds.push_back({clips[index].strClipName, Number(value, "startMs"), Text(value, "event")});
				}
			}
		}
		else
		{
			const string name =
				action.locomotion ? (source->Is_String() ? source->Get_String() : "") : Text(*source, "clip");
			float rate = 1.f;

			if (const auto* value = source->Find("playRate"))
			{
				if (!value->Is_Number())
				{
					throw runtime_error("Invalid play rate");
				}

				rate = static_cast<float>(value->Get_Number());
			}

			clips.push_back({name, 0u, rate, 0u, CEffectEditingSession::New_Id("interaction.clip.")});

			const string effect = Text(*source, "effectAssetId");

			if (!effect.empty())
			{
				ANIMATION_EFFECT_CUE cue;
				cue.strClipName = name;
				cue.strEffectAssetId = effect;
				cue.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ACTION_FACING;
				cues.Cues.push_back(std::move(cue));
			}

			if (const auto* rows = source->Find("effectCues"))
			{
				if (!effect.empty() || !rows->Is_Array() || rows->Get_Array().size() > 256u)
				{
					throw runtime_error("Interaction has incompatible or excessive Effect cues");
				}

				for (const auto& value : rows->Get_Array())
				{
					ANIMATION_EFFECT_CUE cue;
					cue.strClipName = name;
					cue.strEffectAssetId = Text(value, "effectAssetId");
					cue.iStartMs = Number(value, "startMs");
					cue.iEndMs = Number(value, "endMs");
					cue.strAnchorSlotId = Text(value, "anchorSlotId");
					cue.LocalTransform.vPosition = Vector(value, "position");
					cue.LocalTransform.vRotationDegrees = Vector(value, "rotationDegrees");
					cue.LocalTransform.vScale = Vector(value, "scale");

					const auto follow = Text(value, "followPolicy"), stop = Text(value, "stopPolicy"),
							   orientation = Text(value, "orientationPolicy");

					if (cue.strEffectAssetId.empty() || cue.strAnchorSlotId.empty() || cue.iStartMs > 600000u ||
						cue.iEndMs > 600000u || (follow != "FOLLOW" && follow != "SNAPSHOT") ||
						(stop != "NATURAL" && stop != "CUE_END") ||
						(orientation != "ANCHOR" && orientation != "ACTION_FACING") ||
						(stop == "CUE_END" && cue.iEndMs <= cue.iStartMs) || cue.LocalTransform.vScale.x <= 0.f ||
						cue.LocalTransform.vScale.y <= 0.f || cue.LocalTransform.vScale.z <= 0.f)
					{
						throw runtime_error("Invalid interaction Effect cue");
					}

					cue.eFollowPolicy =
						follow == "SNAPSHOT" ? EFFECT_FOLLOW_POLICY::SNAPSHOT : EFFECT_FOLLOW_POLICY::FOLLOW;
					cue.eStopPolicy = stop == "CUE_END" ? EFFECT_STOP_POLICY::CUE_END : EFFECT_STOP_POLICY::NATURAL;
					cue.eOrientationPolicy = orientation == "ACTION_FACING" ? EFFECT_ORIENTATION_POLICY::ACTION_FACING
																			: EFFECT_ORIENTATION_POLICY::ANCHOR;
					cues.Cues.push_back(std::move(cue));
				}
			}
		}

		// 판단 3. clips에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (clips.empty())
		{
			throw runtime_error("This action has no model clips");
		}

		if (action.locomotion && vehicleOwner)
		{
			if (const auto* rows = vehicleOwner->Find("ambientEffectCues"))
			{
				appendLifetime(*rows, clips.front().strClipName, true, externalCues);
			}
		}

		if (!m_Panel || !m_Sequencer || !m_Panel->Select_TargetAsset(action.asset))
		{
			m_Status = m_Panel ? m_Panel->Get_Status() : "Preview is unavailable";
			return false;
		}

		if (const auto model = CAnimationTargetService::Resolve_Model())
		{
			for (auto* document : {&cues, &externalCues})
			{
				for (auto& cue : document->Cues)
				{
					if (cue.eStopPolicy == EFFECT_STOP_POLICY::CUE_END && cue.iEndMs <= cue.iStartMs)
					{
						for (uint32_t index = 0u; index < model->Get_NumAnimations(); ++index)
						{
							if (cue.strClipName == model->Get_AnimationName(index))
							{
								float position = 0.f, ticks = 0.f;
								const auto rate = model->Get_AnimationTickPerSecond(index);

								if (rate > 0.f && model->Get_AnimationProgress(index, position, ticks))
								{
									cue.iEndMs = static_cast<uint32_t>(std::ceil(ticks / rate * 1000.f));
								}
							}
						}
					}
				}
			}
		}

		if (!m_Sequencer->Stage_CharacterAction(
				action.asset,
				binding,
				cues,
				{},
				{},
				action.vehicleId ? "Vehicle" : "KoukuSaydon",
				&externalCues))
		{
			m_Status = m_Sequencer->Status();
			return false;
		}

		m_Selected = action;
		m_BaselineAction = baseline;
		m_HasFlightWindow = hasFlightWindow;
		m_FlightWindow = flightWindow;
		m_FlightClipSeconds = flightSeconds;
		m_FlightDirty = false;

		if (!m_Sequencer->Open_CharacterModelSequence("action." + action.id, false))
		{
			m_Status = m_Sequencer->Status();
			return false;
		}
		else
		{
			m_Status =
				"Product clips loaded. The shared sequencer saves animation, Effect, Sound, Collider and Camera rows.";
		}

		return true;
	}
	catch (const exception& error)
	{
		m_Status = error.what();
		return false;
	}
}

// actions의 내용을 m_MonsterActions로 이동해 보관한다. CRuntimeAssetRoot::Resolve에 monster.modelAssetId를 인자로 전달한다.
bool CCharacterModelWorkbench::Refresh_Monsters()
{
	vector<ACTION> actions;
	string diagnostics;

	// 판단 1. CActorCatalog::Get_Monsters()에서 id에 대응하는 항목을 찾기 위해 monster를 하나씩 대조한다.
	for (const auto& monster : CActorCatalog::Get_Monsters())
	{
		const auto& id = monster.archetypeId;
		const bool valtan = id.starts_with("MONSTER_VALTAN_") || id == "MINIBOSS_LUGARU";
		const bool cards = id.starts_with("MONSTER_KOUKU_CARD_");
		const bool entrance = id == "MONSTER_KOUKU_CMDUP_02" || id == "MONSTER_KOUKU_REUP_04" ||
							  id == "MONSTER_KOUKU_RHKP_06" || id == "MONSTER_KOUKU_CMDGR_03";

		// 판단 1-1. 이번 순회의 시각 기준은 "supported"이다. monster.runtimeStatus 값이 다르면 이 항목을 건너뛴다.
		if (monster.runtimeStatus != "supported" || (!valtan && !cards && !entrance))
		{
			continue;
		}

		const auto descriptor = std::find_if(
			ANIMATION_PREVIEW_ASSETS.begin(),
			ANIMATION_PREVIEW_ASSETS.end(),
			[&](const auto& row)
			{
				return row.pModelAssetId && monster.modelAssetId == row.pModelAssetId &&
					   std::abs(row.fPreviewScale - monster.modelScale) < .000001f &&
					   std::abs(row.fPreviewYawDegrees - monster.modelYawDegrees) < .000001f;
			});
		vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> clips;
		string status;

		if (descriptor == ANIMATION_PREVIEW_ASSETS.end() || !Engine::CWModelDecoder::Read_AnimationCatalog(
																CRuntimeAssetRoot::Resolve(monster.modelAssetId),
																clips,
																status))
		{
			diagnostics += id + ": " +
						   (descriptor == ANIMATION_PREVIEW_ASSETS.end() ? "preview descriptor missing" : status) +
						   ". ";

			// An unavailable package cannot erase another monster's clip inventory.
			// 판단 1-2. actions에 넣을 값은 m_MonsterActions의 각 항목에서 가져온다.
			for (const auto& previous : m_MonsterActions)
			{
				if (previous.monsterArchetype == id)
				{
					actions.push_back(previous);
				}
			}

			continue;
		}

		for (const auto& clip : clips)
		{
			ACTION action;
			action.id = "monster." + id + "." + MonsterClipKey(clip.name);
			action.category = string(valtan ? "Valtan / " : cards ? "Card maze / " : "Kouku entrance / ") + id;
			action.label = clip.name;
			action.asset = descriptor->pAssetName;
			action.monsterArchetype = id;
			action.monsterClip = clip.name;

			const auto attack = std::find_if(
				monster.attackPresentations.begin(),
				monster.attackPresentations.end(),
				[&](const auto& entry)
				{
					return entry.clip == clip.name;
				});

			// 판단 1-3. attack가 monster.attackPresentations의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (attack != monster.attackPresentations.end())
			{
				action.monsterRate = attack->playbackRate;
				action.monsterAttack = !cards;
				action.label = string(cards ? "Reference attack | " : "Attack | ") + clip.name;
			}

			actions.push_back(std::move(action));
		}
	}

	m_MonsterActions = std::move(actions);
	m_MonstersLoaded = true;
	m_MonsterStatus = std::to_string(m_MonsterActions.size()) + " model clips. " + diagnostics;

	return diagnostics.empty();
}

// Is_Dirty 검사를 통과한 경우 false를 반환한다. action 값을 m_Selected에 기록한다. CProjectDataRoot::Resolve에 "Balance/MonsterProfiles.json"를 인자로 전달한다.
bool CCharacterModelWorkbench::Select_Monster(const ACTION& action)
{
	try
	{
		if (Is_Dirty())
		{
			m_MonsterStatus = "Save the current preview sequence before changing its monster.";
			return false;
		}

		const auto* monster = CActorCatalog::Find_Monster(action.monsterArchetype);

		// 판단 1. monster의 멤버 modelAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!monster)
		{
			throw runtime_error("Monster catalog owner is unavailable");
		}

		Json root;
		string bytes;

		if (!Read(CProjectDataRoot::Resolve("Balance/MonsterProfiles.json"), bytes, root, m_MonsterStatus))
		{
			return false;
		}

		const Json* profile = nullptr;

		for (const auto& value : Array(root, "profiles"))
		{
			if (Text(value, "archetypeId") == action.monsterArchetype)
			{
				profile = &value;
			}
		}

		if (!profile)
		{
			throw runtime_error("Monster combat profile is unavailable");
		}

		const auto metric = [&](const char* key)
		{
			const auto* value = profile->Find(key);

			// 판단 2. value의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!value || !value->Is_Number() || !std::isfinite(value->Get_Number()) || value->Get_Number() < 0.0)
			{
				throw runtime_error(string("Invalid monster metric: ") + key);
			}

			return value->Get_Number();
		};
		const auto radius = metric("collisionRadius"), range = metric("attackRange");
		const auto windup = Number(*profile, "attackWindupMs");
		const auto active = Number(*profile, "attackActiveMs");
		const auto recovery = Number(*profile, "attackRecoveryMs");

		if (radius <= 0.0 || radius > 100.0 || range > 100.0 || uint64_t(windup) + active + recovery > 599980u)
		{
			throw runtime_error("Monster combat profile exceeds preview limits");
		}

		vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> clips;

		if (!Engine::CWModelDecoder::Read_AnimationCatalog(
				CRuntimeAssetRoot::Resolve(monster->modelAssetId),
				clips,
				m_MonsterStatus))
		{
			return false;
		}

		const auto source = std::find_if(
			clips.begin(),
			clips.end(),
			[&](const auto& clip)
			{
				return clip.name == action.monsterClip;
			});

		// 판단 3. action.monsterRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (source == clips.end() || !std::isfinite(action.monsterRate) || action.monsterRate <= 0.f)
		{
			throw runtime_error("The selected monster clip or rate is unavailable");
		}

		const auto clipMs =
			std::ceil(source->durationTicks / Engine::CAnimation::COOKED_TICK_RATE / action.monsterRate * 1000.0);

		if (!std::isfinite(clipMs) || clipMs <= 0.0 || clipMs > 599980.0)
		{
			throw runtime_error("The selected monster clip duration is invalid");
		}

		const auto duration =
			static_cast<uint32_t>((std::max)(clipMs, action.monsterAttack ? double(windup + active + recovery) : 1.0));
		ANIMATION_SKILL_BINDING binding;
		binding.Stages.push_back({});
		binding.Stages.front().Clips.push_back(
			{action.monsterClip, 0u, action.monsterRate, 0u, "monster.preview.clip"});
		ANIMATION_EFFECT_CUE_DOCUMENT cues;
		cues.strAnimationAssetId = action.asset;
		vector<CHARACTER_ACTION_COMBAT_ROW> combat;
		CHARACTER_ACTION_COMBAT_ROW body;
		body.strColliderId = "monster.preview.body";
		body.strResultKind = "Body | Server collisionRadius";
		body.fRange = radius;
		body.iRepeatMs = 34u;
		body.iRepeatCount = (duration + 33u) / 34u;
		combat.push_back(body);

		if (action.monsterAttack)
		{
			CHARACTER_ACTION_COMBAT_ROW hit;
			hit.strColliderId = "monster.preview.attack";
			hit.strResultKind = "Damage | attackRange + collisionRadius";
			hit.fRange = radius + range;
			hit.iTimeMs = windup;
			// Ordinary MonsterBrain applies exactly one overlap on its first active tick.
			combat.push_back(hit);
		}

		if (!m_Panel || !m_Sequencer || !m_Panel->Select_TargetAsset(action.asset))
		{
			m_MonsterStatus = m_Panel ? m_Panel->Get_Status() : "Preview is unavailable";
			return false;
		}

		if (!m_Sequencer->Stage_CharacterAction(action.asset, binding, cues, combat, {}, "KoukuSaydon"))
		{
			m_MonsterStatus = m_Sequencer->Status();
			return false;
		}

		m_Selected = action;
		m_HasFlightWindow = m_FlightDirty = false;

		if (!m_Sequencer->Open_CharacterModelSequence("action." + action.id))
		{
			m_Status = m_MonsterStatus = m_Sequencer->Status();
			return false;
		}

		m_Status = "Monster clips and Server collider dimensions loaded. Body radius=" + std::to_string(radius) +
				   " m; attack radius=" + std::to_string(radius + range) + " m; windup=" + std::to_string(windup) +
				   " ms. ";

		if (action.monsterArchetype.starts_with("MONSTER_KOUKU_CARD_"))
		{
			m_Status +=
				"Card maze soldiers use the maze contact controller; reference attack clips do not create a MonsterBrain hit.";
		}
		else
		{
			m_Status +=
				"Attack overlap occurs once on the first active tick. Saved preview sequences do not change MonsterProfiles.";
		}

		m_MonsterStatus = m_Status;
		return true;
	}
	catch (const exception& error)
	{
		m_MonsterStatus = error.what();
		return false;
	}
}

// replacement의 내용을 m_BaselineAction로 이동해 보관한다. m_Sequencer에 Export_CharacterModelAction를 전달한다. 이 단계에 사용하는 인자는 binding, cues, m_Status이다.
bool CCharacterModelWorkbench::Save_Product()
{
	try
	{
		ANIMATION_SKILL_BINDING binding;
		binding.iSkillId = m_Selected.skillId;
		ANIMATION_EFFECT_CUE_DOCUMENT cues;

		if (!m_Sequencer->Export_CharacterModelAction(
				binding,
				cues,
				m_Selected.vehicleId ? "Vehicle" : "KoukuSaydon",
				m_Status))
		{
			return false;
		}

		const auto& clips = binding.Stages.front().Clips;

		// 판단 1. clips에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
		if (clips.empty() || clips.size() > 16u)
		{
			throw runtime_error("Product action requires 1 to 16 clips");
		}

		if (!m_Selected.sourceAction)
		{
			for (const auto& clip : clips)
			{
				if (clip.iSourceStartMs || clip.iPlayMs || (m_Selected.vehicleId && clip.fPlayRate != 1.f))
				{
					throw runtime_error(
						"Bake source trim/rate into an authored bone clip before assigning it to this Product owner");
				}
			}
		}

		set<string> names;

		for (const auto& clip : clips)
		{
			// 판단 2. names의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
			if (!names.insert(clip.strClipName).second)
			{
				throw runtime_error(
					"Product cue mapping needs unique clip names; combine repeated source stages into one authored clip");
			}
		}

		const auto indexOf = [&](const string& name)
		{
			const auto it = std::find_if(
				clips.begin(),
				clips.end(),
				[&](const auto& clip)
				{
					return clip.strClipName == name;
				});

			// 판단 3. clips의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 예외로 전달한다.
			if (it == clips.end())
			{
				throw runtime_error("Cue has no exact clip occurrence");
			}

			return static_cast<uint32_t>(it - clips.begin());
		};
		Json replacement = m_BaselineAction;

		if (m_Selected.lifetime)
		{
			if (clips.size() != 1u || !cues.Sounds.empty())
			{
				throw runtime_error("Mount lifetime owner stores only Effect rows; save the full sequence separately");
			}

			Json::ARRAY effects;
			set<pair<string, uint32_t>> unique;

			// 판단 4. effects에 넣을 값은 cues.Cues의 각 항목에서 가져온다.
			for (const auto& cue : cues.Cues)
			{
				if (!IdentityTransform(cue) || cue.eFollowPolicy != EFFECT_FOLLOW_POLICY::FOLLOW)
				{
					throw runtime_error(
						"Mount lifetime Effects follow the source model root; tune their internal anchors in the Effect editor");
				}

				// 판단 4-1. unique의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
				if (cue.iStartMs > 60000u || !unique.emplace(cue.strEffectAssetId, cue.iStartMs).second)
				{
					throw runtime_error("Mount lifetime cues require unique asset/start pairs and start <= 60000 ms");
				}

				effects.push_back(
					Json::Object(
						{{"effectAssetId", Json::String(cue.strEffectAssetId)},
						 {"startMs", Json::Number(cue.iStartMs)},
						 {"stopPolicy",
						  Json::String(m_Selected.mode == "ambientEffectCues" ? "MOUNT_END" : "NATURAL")}}));
			}

			if (effects.size() > 256u)
			{
				throw runtime_error("Too many mount lifetime cues");
			}

			replacement = Json::Array(std::move(effects));
		}
		else if (m_Selected.locomotion)
		{
			if (clips.size() != 1u || !cues.Cues.empty() || !cues.Sounds.empty())
			{
				throw runtime_error(
					"Locomotion binding owns one animation; retain Effect/Sound rows with Save Effect Sequence");
			}

			replacement = Json::String(clips.front().strClipName);
		}
		else if (!m_Selected.vehicleId)
		{
			if (clips.size() != 1u || cues.Cues.size() > 256u || !cues.Sounds.empty())
			{
				throw runtime_error(
					"Interaction binding owns one animation and up to 256 Effect cues; Sound has a separate owner");
			}

			Set(replacement, "clip", Json::String(clips.front().strClipName));
			Set(replacement, "playRate", Json::Number(clips.front().fPlayRate));

			auto fields = replacement.Get_Object();
			fields.erase("effectAssetId");
			replacement = Json::Object(std::move(fields));
			Json::ARRAY effects;

			for (const auto& cue : cues.Cues)
			{
				if (cue.iStartMs > 600000u || cue.iEndMs > 600000u)
				{
					throw runtime_error("Interaction cue source time exceeds 600000 ms");
				}

				effects.push_back(
					Json::Object(
						{{"effectAssetId", Json::String(cue.strEffectAssetId)},
						 {"startMs", Json::Number(cue.iStartMs)},
						 {"endMs", Json::Number(cue.iEndMs)},
						 {"anchorSlotId", Json::String(cue.strAnchorSlotId)},
						 {"position", Vector(cue.LocalTransform.vPosition)},
						 {"rotationDegrees", Vector(cue.LocalTransform.vRotationDegrees)},
						 {"scale", Vector(cue.LocalTransform.vScale)},
						 {"followPolicy",
						  Json::String(cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT ? "SNAPSHOT" : "FOLLOW")},
						 {"stopPolicy",
						  Json::String(cue.eStopPolicy == EFFECT_STOP_POLICY::CUE_END ? "CUE_END" : "NATURAL")},
						 {"orientationPolicy",
						  Json::String(
							  cue.eOrientationPolicy == EFFECT_ORIENTATION_POLICY::ACTION_FACING ? "ACTION_FACING"
																								 : "ANCHOR")}}));
			}

			Set(replacement, "effectCues", Json::Array(std::move(effects)));
		}
		else
		{
			Json::ARRAY values;

			for (const auto& clip : clips)
			{
				if (m_Selected.sourceAction)
				{
					values.push_back(
						Json::Object(
							{{"clip", Json::String(clip.strClipName)},
							 {"playRate", Json::Number(clip.fPlayRate)},
							 {"sourceStartMs", Json::Number(clip.iSourceStartMs)},
							 {"playMs", Json::Number(clip.iPlayMs)}}));
				}
				else
				{
					values.push_back(Json::String(clip.strClipName));
				}
			}

			Set(replacement, m_Selected.sourceAction ? "clips" : "vehicleClips", Json::Array(std::move(values)));
			Json::ARRAY effects, sounds;

			for (const auto& cue : cues.Cues)
			{
				if (!IdentityTransform(cue))
				{
					throw runtime_error(
						"Mount Product Effects use source root transforms; tune group transforms in the Effect document or save this sequence");
				}

				effects.push_back(
					Json::Object(
						{{"clipIndex", Json::Number(indexOf(cue.strClipName))},
						 {"effectAssetId", Json::String(cue.strEffectAssetId)},
						 {"startMs", Json::Number(cue.iStartMs)},
						 {"stopPolicy",
						  Json::String(cue.eStopPolicy == EFFECT_STOP_POLICY::NATURAL ? "NATURAL" : "CUE_END")},
						 {"followPolicy",
						  Json::String(cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT ? "SNAPSHOT" : "FOLLOW")}}));
			}

			for (const auto& cue : cues.Sounds)
			{
				sounds.push_back(
					Json::Object(
						{{"clipIndex", Json::Number(indexOf(cue.strClipName))},
						 {"startMs", Json::Number(cue.iStartMs)},
						 {"event", Json::String(cue.strEventName)}}));
			}

			if (effects.size() > 256u || sounds.size() > 256u)
			{
				throw runtime_error("Too many Product cues");
			}

			Set(replacement, "effectCues", Json::Array(std::move(effects)));
			Set(replacement, "soundCues", Json::Array(std::move(sounds)));
		}

		if (m_HasFlightWindow)
		{
			ValidateFlightWindow(m_Selected.vehicleId, replacement, m_FlightWindow);
			Set(replacement, "flightWindow", FlightWindowJson(m_FlightWindow));
		}

		Json current;
		string currentBytes;

		if (!Read(Owner_Path(m_Selected), currentBytes, current, m_Status))
		{
			return false;
		}

		const auto* currentAction = Find_Action(current, m_Selected);

		if (!currentAction || Serialize(*currentAction) != Serialize(m_BaselineAction))
		{
			throw runtime_error("This action changed externally; saved owner and current sequence are preserved");
		}

		if (!Replace_Action(current, m_Selected, replacement))
		{
			throw runtime_error("The selected stable action no longer exists");
		}

		if (!Commit(Owner_Path(m_Selected), currentBytes, current, m_Status))
		{
			return false;
		}

		m_BaselineAction = std::move(replacement);
		m_FlightDirty = false;
		m_Status =
			m_Selected.sourceAction
				? "Saved source action clips and cues; Save Effect Sequence retains all editable rows."
				: "Saved Product presentation binding. It is read on the next Character spawn / Client catalog load. Save Effect Sequence also retains the full authoring arrangement.";
		return true;
	}
	catch (const exception& error)
	{
		m_Status = error.what();
		return false;
	}
}

// replacement의 내용을 m_BaselineAction로 이동해 보관한다. Commit에 bytes, current, m_Status를 인자로 전달한다.
bool CCharacterModelWorkbench::Save_FlightLogic()
{
	try
	{
		if (!m_HasFlightWindow)
		{
			return false;
		}

		const float duration = ValidateFlightWindow(m_Selected.vehicleId, m_BaselineAction, m_FlightWindow);
		Json current;
		string bytes;

		if (!Read(Owner_Path(m_Selected), bytes, current, m_Status))
		{
			return false;
		}

		const auto* action = Find_Action(current, m_Selected);

		// 판단 1. 편집을 시작할 때의 액션과 최신 파일의 액션이 같아야 교체할 수 있다. 그 사이 다른 저장이 있었으면 현재 파일을 보존한다.
		if (!action || Serialize(*action) != Serialize(m_BaselineAction))
		{
			throw runtime_error("Flight action changed externally; current document and draft preserved");
		}

		Json replacement = *action;

		Set(replacement, "flightWindow", FlightWindowJson(m_FlightWindow));

		if (!Replace_Action(current, m_Selected, replacement))
		{
			throw runtime_error("Flight action no longer exists");
		}

		if (!Commit(Owner_Path(m_Selected), bytes, current, m_Status))
		{
			return false;
		}

		m_BaselineAction = std::move(replacement);
		m_FlightClipSeconds = duration;
		m_FlightDirty = false;
		m_Status = "Saved flight logic. Publish VehicleProfiles and restart Server and Client to apply it.";
		return true;
	}
	catch (const exception& error)
	{
		m_Status = error.what();
		return false;
	}
}

// 화면의 “Save Flight Logic” 항목의 입력 분기에서 Save_FlightLogic를 호출해 편집 명령을 적용한다.
void CCharacterModelWorkbench::Render_FlightLogic()
{
	if (!m_HasFlightWindow)
	{
		return;
	}

	ImGui::SeparatorText("Ancient Sea flight logic");
	ImGui::TextWrapped("E: take off / land. WASD: fly. Hold Space: ascend. Hold Ctrl: descend. Left drag: orbit.");
	m_FlightDirty |=
		ImGui::DragFloat("Wing loop start (seconds)", &m_FlightWindow[0], 1.f / 30.f, 0.f, m_FlightClipSeconds, "%.3f");
	m_FlightDirty |=
		ImGui::DragFloat("Wing loop end (seconds)", &m_FlightWindow[1], 1.f / 30.f, 0.f, m_FlightClipSeconds, "%.3f");
	m_FlightDirty |=
		ImGui::DragFloat("Landing start (seconds)", &m_FlightWindow[2], 1.f / 30.f, 0.f, m_FlightClipSeconds, "%.3f");
	ImGui::Text(
		"Takeoff: 0 - %.3fs | Repeat: %.3f - %.3fs | Landing: %.3f - %.3fs",
		m_FlightWindow[0],
		m_FlightWindow[0],
		m_FlightWindow[1],
		m_FlightWindow[2],
		m_FlightClipSeconds);

	// 판단 1. ‘Save Flight Logic’에 선택 입력이 들어온 프레임에만 Save_FlightLogic을 호출한다.
	if (ImGui::Button("Save Flight Logic"))
	{
		Save_FlightLogic();
	}

	ImGui::SameLine();

	if (ImGui::Button("Discard Flight Changes"))
	{
		try
		{
			Read_FlightWindow(m_BaselineAction, m_FlightWindow);
			m_FlightDirty = false;
		}
		catch (const exception& error)
		{
			m_Status = error.what();
		}
	}

	ImGui::TextWrapped(
		"Flight windows use the source clip timeline. Save Flight Logic preserves the animation, Effect and Sound drafts. Publish-VehicleProfiles.ps1 derives Server takeoff and landing durations from this saved window.");
}

// 시퀀서와 선택한 몬스터·합성 대상이 유효할 때만 현재 구성의 저장을 진행한다.
bool CCharacterModelWorkbench::Save_Composition()
{
	// 판단 1. m_Sequencer의 멤버 Save_WorkbenchSequence에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Sequencer)
	{
		return false;
	}

	if (m_Selected.monsterArchetype.empty() && !Save_Product())
	{
		return false;
	}

	if (!m_Sequencer->Save_WorkbenchSequence())
	{
		m_Status = "Product binding saved; composition arrangement was not saved: " + m_Sequencer->Status();
		return false;
	}

	m_Status =
		m_Selected.monsterArchetype.empty()
			? "Saved Product binding and the full composition. Re-enter the character to reload its presentation."
			: "Saved monster preview arrangement. MonsterProfiles remains the gameplay owner.";

	return true;
}

// 호출 위치 · CCharacterModelWorkbench::Select
// root에서 "actions", "vehicles", "modes" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
const Json* CCharacterModelWorkbench::Find_Action(const Json& root, const ACTION& action) const
{
	if (action.sourceAction)
	{
		// 판단 1. Array(root, "actions")의 항목이 조건을 만족하면 &value을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
		for (const auto& value : Array(root, "actions"))
		{
			if (Text(value, "actionId") == action.mode)
			{
				return &value;
			}
		}

		return nullptr;
	}

	if (action.vehicleId)
	{
		for (const auto& vehicle : Array(root, "vehicles"))
		{
			if (Number(vehicle, "vehicleId") == action.vehicleId)
			{
				if (action.locomotion || action.lifetime)
				{
					return vehicle.Find(action.mode.c_str());
				}

				for (const auto& skill : Array(vehicle, "skills"))
				{
					if (Number(skill, "skillId") == action.skillId)
					{
						return &skill;
					}
				}
			}
		}
	}
	else
	{
		for (const auto& mode : Array(root, "modes"))
		{
			if (Text(mode, "mode") == action.mode)
			{
				const auto& skills = Array(mode, "skills");

				return action.modeSlot < skills.size() ? &skills[action.modeSlot] : nullptr;
			}
		}
	}

	return nullptr;
}

// 호출 위치 · CCharacterModelWorkbench::Save_Product
// 입력 root를 Set에 전달한다.
bool CCharacterModelWorkbench::Replace_Action(Json& root, const ACTION& action, Json replacement) const
{
	// 판단 1. CCharacterModelWorkbench::Save_Product에서 이 반환값을 받으면 m_BaselineAction 단계에 들어가기 전에 반환한다.
	if (action.sourceAction)
	{
		auto actions = Array(root, "actions");

		for (auto& value : actions)
		{
			if (Text(value, "actionId") == action.mode)
			{
				value = std::move(replacement);
				Set(root, "actions", Json::Array(std::move(actions)));
				return true;
			}
		}

		return false;
	}

	auto parents = Array(root, action.vehicleId ? "vehicles" : "modes");

	for (auto& parent : parents)
	{
		if (action.vehicleId ? Number(parent, "vehicleId") != action.vehicleId : Text(parent, "mode") != action.mode)
		{
			continue;
		}

		if (action.locomotion || action.lifetime)
		{
			Set(parent, action.mode.c_str(), std::move(replacement));
		}
		else
		{
			auto skills = Array(parent, "skills");
			bool found = false;

			for (size_t index = 0; index < skills.size(); ++index)
			{
				if (action.vehicleId ? Number(skills[index], "skillId") == action.skillId : index == action.modeSlot)
				{
					skills[index] = std::move(replacement);
					found = true;
					break;
				}
			}

			if (!found)
			{
				return false;
			}

			Set(parent, "skills", Json::Array(std::move(skills)));
		}

		Set(root, action.vehicleId ? "vehicles" : "modes", Json::Array(std::move(parents)));
		return true;
	}

	return false;
}

// CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
std::filesystem::path CCharacterModelWorkbench::Owner_Path(const ACTION& action) const
{
	// 판단 1. 편집한 동작의 출처가 원본 액션인지 탑승물인지에 따라 저장을 소유하는 문서가 다르다. 출처가 명시된 경로부터 선택한다.
	if (action.sourceAction)
	{
		return CProjectDataRoot::Resolve(
			std::filesystem::path("Animation/Authored") / action.asset / (action.asset + ".modelactions.json"));
	}

	if (action.vehicleId)
	{
		return CProjectDataRoot::Resolve("Actors/VehicleCatalog.json");
	}

	if (action.asset == "MN_RPCZ_00-1")
	{
		return CProjectDataRoot::Resolve("Animation/Authored/KoukuSaydon/Clown.interactionbindings.json");
	}

	return CProjectDataRoot::Resolve(
		std::filesystem::path("Animation/Authored") / action.asset / (action.asset + ".interactionbindings.json"));
}

NS_END
