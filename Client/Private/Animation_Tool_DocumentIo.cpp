#include "imgui.h"
#include "Client_StdDefines.h"
#include "Animation_Tool_Internal.h"
#include "Animation.h"
#include "AnimationTargetService.h"
#include "Loading_CharacterBoneAnimation.h"
#include "AnimationPreviewAssets.h"
#include "BinaryAsset/WModelDecoder.h"
#include "Loading_EffectCatalog.h"
#include "DataJson.h"
#include "Model.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include <charconv>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <io.h>

NS_BEGIN(Client)

unordered_map<string, string> Read_CompositionAnimationDisplayNames(const string& assetName)
{
	unordered_map<string, string> names;

	// This is a display projection of existing authoring/reference documents.
	// Missing labels never remove a real installed clip from the inventory.
	const auto reference =
		CProjectDataRoot::Resolve(std::filesystem::path("Animation/Reference") / assetName / (assetName + ".clipmap"));
	ifstream input(reference, std::ios::binary);
	string line;

	while (std::getline(input, line))
	{
		if (line.empty() || line.front() != '"')
		{
			continue;
		}

		istringstream row(line);
		string clip, label;

		if (!(row >> std::quoted(clip)))
		{
			continue;
		}

		const auto name = line.find("name=", static_cast<size_t>(row.tellg()));

		if (name == string::npos)
		{
			continue;
		}

		istringstream value(line.substr(name + 5u));

		if (value >> std::quoted(label); !label.empty())
		{
			names[clip] = std::move(label);
		}
	}

	for (const auto& profile : KOUKU_SAYDON_ACTION_PROFILES)
	{
		if (assetName != profile.pPreviewAssetName)
		{
			continue;
		}

		string bytes, status;
		KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT referenceActions;

		// 판단 1. 이번 순회의 ID 기준은 profile이다. referenceActions.strProfileId 값이 다르면 이 항목을 건너뛴다.
		if (!Read_BoundedFile(
				CKoukuSaydonAnimationActionDocument::Resolve_ReferencePath(profile.pProfileId),
				16u * 1024u * 1024u,
				bytes,
				status) ||
			!CKoukuSaydonAnimationActionDocument::Parse_ReferenceText(bytes, referenceActions, status, true) ||
			referenceActions.strProfileId != profile.pProfileId ||
			referenceActions.strModelAssetId != profile.pModelAssetId)
		{
			continue;
		}

		for (const auto& action : referenceActions.Actions)
		{
			// 판단 2. 빈 이름로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
			if (action.strDisplayName.empty())
			{
				continue;
			}

			for (const auto& stage : action.Stages)
			{
				for (const auto& slot : stage.Slots)
				{
					if (slot.strRuntimeClip.empty())
					{
						continue;
					}

					auto [entry, inserted] = names.emplace(slot.strRuntimeClip, action.strDisplayName);

					if (!inserted && entry->second.find(action.strDisplayName) == string::npos)
					{
						entry->second += " / " + action.strDisplayName;
					}
				}
			}
		}
	}

	const auto bindingPath = CAnimationSkillBindingDocument::Resolve_Path(assetName);
	error_code error;
	const auto size = std::filesystem::file_size(bindingPath, error);

	if (error || size > 16u * 1024u * 1024u)
	{
		return names;
	}

	ifstream bindingSource(bindingPath, std::ios::binary);
	const string bytes((std::istreambuf_iterator<char>(bindingSource)), {});
	ANIMATION_SKILL_BINDING_DOCUMENT bindings;
	string status;

	if (!bindingSource || bindingSource.bad() || !CAnimationSkillBindingDocument::Parse_Text(bytes, bindings, status) ||
		bindings.strAnimationAssetId != assetName)
	{
		return names;
	}

	unordered_map<string, string> authoredNames;

	for (const auto& binding : bindings.Bindings)
	{
		const auto* skill = CPlayerSkillCatalog::Find_ById(binding.iSkillId);

		// 판단 3. skill의 멤버 strInputSlot에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!skill || skill->eCharacterClass != bindings.eCharacterClass)
		{
			continue;
		}

		const string label = skill->strInputSlot + " | " + skill->strDisplayName;

		for (const auto& stage : binding.Stages)
		{
			for (const auto& clip : stage.Clips)
			{
				auto [entry, inserted] = authoredNames.emplace(clip.strClipName, label);

				if (!inserted && entry->second.find(label) == string::npos)
				{
					entry->second += " / " + label;
				}
			}
		}
	}

	for (auto& [clip, label] : authoredNames)
	{
		names[clip] = std::move(label);
	}

	return names;
}

// 호출 위치 · Read_WorldAnimationResources
// key로 지정한 JSON 값을 문자열 형식으로 읽는다.
static string WorldText(const Client::DATA_JSON_VALUE& row, const char* key)
{
	const auto* value = row.Find(key);

	return value && value->Is_String() ? value->Get_String() : string{};
}

static bool Retain_WorldAnimationRows(
	vector<COMPOSITION_ANIMATION_RESOURCE>& resources,
	const vector<COMPOSITION_ANIMATION_RESOURCE>& previous,
	string& diagnostics,
	const string& error)
{
	diagnostics += " World Object inventory: " + error + "; previous rows retained. ";

	// 판단 1. resources에 넣을 값은 previous의 각 항목에서 가져온다.
	for (const auto& row : previous)
	{
		if (!row.strWorldObjectId.empty())
		{
			resources.push_back(row);
		}
	}

	return false;
}

// 같은 모델의 클립 목록은 이번 탐색 동안만 공유한다. 읽지 못한 모델은 이전 행을 유지한다.
struct WORLD_ANIMATION_INVENTORY final
{
	void Read_Source(const COMPOSITION_ANIMATION_RESOURCE& base, const string& source)
	{
		if (source.empty())
		{
			return;
		}

		if (!catalogs.contains(source) && !failedModels.contains(source))
		{
			vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> catalog;
			const auto file = CRuntimeAssetRoot::Resolve(source);

			if (file.empty() || !Engine::CWModelDecoder::Read_AnimationCatalog(file, catalog, status))
			{
				failedModels.insert(source);
				diagnostics += " " + source + ": " + status;
			}
			else
			{
				catalogs.emplace(source, std::move(catalog));
			}
		}

		if (failedModels.contains(source))
		{
			complete = false;

			// 판단 1. resources에 넣을 값은 previous의 각 항목에서 가져온다.
			for (const auto& old : previous)
			{
				if (old.strWorldObjectId == base.strWorldObjectId && old.strSourceAssetId == source &&
					!old.Is_WorldMotion())
				{
					resources.push_back(old);
				}
			}

			return;
		}

		for (const auto& clip : catalogs.at(source))
		{
			const double duration =
				std::round(double(clip.durationTicks) / Engine::CAnimation::COOKED_TICK_RATE * 1000.);

			// 판단 2. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (clip.name.empty() || !std::isfinite(duration) || duration < 1. || duration > 600000.)
			{
				continue;
			}

			auto row = base;
			row.strSourceAssetId = source;
			row.strRuntimeClip = row.strDisplayName = clip.name;
			row.fDurationTicks = clip.durationTicks;
			row.fTicksPerSecond = Engine::CAnimation::COOKED_TICK_RATE;
			row.iDurationMs = static_cast<uint32_t>(duration);
			row.CategoryPath.push_back("Native clips");
			resources.push_back(std::move(row));
		}
	}
	vector<COMPOSITION_ANIMATION_RESOURCE>& resources;
	const vector<COMPOSITION_ANIMATION_RESOURCE>& previous;
	string& diagnostics;
	string& status;
	bool& complete;
	unordered_map<string, vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY>> catalogs;
	unordered_set<string> failedModels;
};

// 목록은 저장된 이름·identity만 투영한다. 실제 Motion 재생과 편집 검증은 기존 WorldObjectTool이 소유한다.
// 네이티브 clip이 없는 분열 공을 임의 Animation으로 만들지 않고 명시적인 Object Motion으로 남긴다.
// 호출 위치 · Read_CompositionAnimationResources
static bool Read_WorldAnimationResources(
	vector<Client::COMPOSITION_ANIMATION_RESOURCE>& resources,
	const vector<Client::COMPOSITION_ANIMATION_RESOURCE>& previous,
	string& diagnostics)
{
	constexpr const char* area = "LV_LUT_MIDNIGHTC_ED";
	const auto path = CProjectDataRoot::Resolve(
		std::filesystem::path("Maps/Authoring") / area / (string(area) + ".worldsequences.json"));

	error_code error;
	const auto bytes = std::filesystem::file_size(path, error);

	if (error || bytes > 16u * 1024u * 1024u)
	{
		return Retain_WorldAnimationRows(resources, previous, diagnostics, "source unavailable or exceeds 16 MiB");
	}

	ifstream input(path, std::ios::binary);
	const string text((std::istreambuf_iterator<char>(input)), {});
	DATA_JSON_VALUE root;
	string status;

	if (!input || input.bad() || text.size() != bytes || !CDataJson::Parse(text, root, status) ||
		WorldText(root, "schema") != "lostark.world-sequences" || WorldText(root, "areaId") != area)
	{
		return Retain_WorldAnimationRows(resources, previous, diagnostics, "invalid source: " + status);
	}

	const auto* objects = root.Find("objectResources");
	const auto* instances = root.Find("instances");
	const auto* templates = root.Find("templates");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 objects의 JSON 형식을 먼저 확인한다.
	if (!objects || !objects->Is_Array() || !instances || !instances->Is_Array() || !templates ||
		!templates->Is_Array())
	{
		return Retain_WorldAnimationRows(resources, previous, diagnostics, "missing object/motion arrays");
	}

	unordered_map<string, const DATA_JSON_VALUE*> motions;

	for (const auto& row : templates->Get_Array())
	{
		motions.emplace(WorldText(row, "sequenceId"), &row);
	}

	// 같은 WModel을 사용하는 여러 크기/이름의 Object는 한 번만 디코드하되 각각의 stable ID를 유지한다.
	unordered_set<string> objectIds;
	bool complete = true;

	for (const auto& object : objects->Get_Array())
	{
		const auto id = WorldText(object, "objectId");
		const auto modelId = WorldText(object, "modelAssetId");
		const auto* scale = object.Find("modelPreScale");
		const auto* animated = object.Find("animated");
		const auto donor = WorldText(object, "animationSetAssetId");

		if (!animated || !animated->Is_Boolean() || id.empty() || !objectIds.insert(id).second || !scale ||
			!scale->Is_Number() || !std::isfinite(scale->Get_Number()) || scale->Get_Number() <= 0. ||
			scale->Get_Number() > 100000. || (!modelId.empty() && CRuntimeAssetRoot::Resolve(modelId).empty()) ||
			(!donor.empty() && CRuntimeAssetRoot::Resolve(donor).empty()))
		{
			return Retain_WorldAnimationRows(resources, previous, diagnostics, "invalid object identity/model/scale");
		}
	}

	WORLD_ANIMATION_INVENTORY inventory{resources, previous, diagnostics, status, complete};

	for (const auto& object : objects->Get_Array())
	{
		COMPOSITION_ANIMATION_RESOURCE base;
		base.strWorldObjectId = WorldText(object, "objectId");
		base.strTargetAssetName = "WorldObject:" + base.strWorldObjectId;
		base.strModelAssetId = base.strSourceAssetId = WorldText(object, "modelAssetId");
		base.strProfileId = base.strTargetAssetName;
		base.strAnimationSetAssetId = WorldText(object, "animationSetAssetId");
		base.fModelPreScale = static_cast<float>(object.Find("modelPreScale")->Get_Number());

		auto label = WorldText(object, "displayName");

		if (label.empty())
		{
			label = base.strWorldObjectId;
		}

		if (!base.strModelAssetId.empty())
		{
			label += " [" + std::filesystem::path(base.strModelAssetId).stem().string() + "]";
		}

		base.CategoryPath = {"World", label};

		const auto* animated = object.Find("animated");

		if (animated && animated->Is_Boolean() && animated->Get_Boolean() && !base.strModelAssetId.empty())
		{
			inventory.Read_Source(base, base.strModelAssetId);
			inventory.Read_Source(base, WorldText(object, "animationSetAssetId"));
		}

		bool hasMotion = false;

		// 판단 2. row.CategoryPath에 넣을 값은 instances->Get_Array()의 각 항목에서 가져온다.
		for (const auto& instance : instances->Get_Array())
		{
			const auto* bindings = instance.Find("bindings");
			bool owns = false;

			// 판단 2-1. bindings의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
			if (bindings && bindings->Is_Array())
			{
				for (const auto& binding : bindings->Get_Array())
				{
					owns |= WorldText(binding, "targetKind") == "OBJECT_RESOURCE" &&
							WorldText(binding, "targetId") == base.strWorldObjectId;
				}
			}

			const auto instanceId = WorldText(instance, "instanceId");
			const auto* grouped = object.Find("motionInstanceIds");

			if (grouped && grouped->Is_Array())
			{
				for (const auto& value : grouped->Get_Array())
				{
					owns |= value.Is_String() && value.Get_String() == instanceId;
				}
			}

			owns |= WorldText(object, "sequenceInstanceId") == instanceId && !instanceId.empty();

			if (!owns || instanceId.empty())
			{
				continue;
			}

			const auto motion = motions.find(WorldText(instance, "templateId"));

			// 판단 2-2. motions의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 complete에 false 값을 저장한다.
			if (motion == motions.end())
			{
				complete = false;
				continue;
			}

			auto row = base;
			row.strWorldMotionId = instanceId;
			row.strDisplayName = WorldText(*motion->second, "displayName");

			if (row.strDisplayName.empty())
			{
				row.strDisplayName = instanceId;
			}

			row.strDisplayName += " [Object Motion]";
			row.CategoryPath.push_back("Object Motions");

			const auto* duration = motion->second->Find("durationMs");

			if (duration && duration->Is_Number() && duration->Get_Number() > 0. && duration->Get_Number() <= 600000.)
			{
				row.iDurationMs = static_cast<uint32_t>(duration->Get_Number());
			}

			resources.push_back(std::move(row));
			hasMotion = true;
		}

		if (!hasMotion)
		{
			base.strDisplayName = "Open Object / " + label;
			base.CategoryPath.push_back("Object Motions");
			resources.push_back(std::move(base));
		}
	}

	return complete;
}

static bool Compare_AnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE& left, const COMPOSITION_ANIMATION_RESOURCE& right)
{
	return std::tie(left.strTargetAssetName, left.strRuntimeClip, left.strSourceAssetId, left.strWorldMotionId) <
		   std::tie(right.strTargetAssetName, right.strRuntimeClip, right.strSourceAssetId, right.strWorldMotionId);
}

bool Read_CompositionAnimationResources(vector<COMPOSITION_ANIMATION_RESOURCE>& outResources, string& outStatus)
{
	const auto previousResources = outResources;
	vector<COMPOSITION_ANIMATION_RESOURCE> resources;
	string diagnostics;
	bool_t succeeded = true;

	// 판단 1. resources에 넣을 값은 COMPOSITION_ANIMATION_TARGET_ASSET_NAMES의 각 항목에서 가져온다.
	for (const char* targetName : COMPOSITION_ANIMATION_TARGET_ASSET_NAMES)
	{
		const auto* asset = Find_PreviewAsset(targetName);

		// 판단 1-1. asset의 멤버 pModelAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == asset)
		{
			succeeded = false;
			diagnostics += string(targetName) + ": preview descriptor is missing. ";

			// 판단 1-1-1. resources에 넣을 값은 previousResources의 각 항목에서 가져온다.
			for (const auto& previous : previousResources)
			{
				if (previous.strTargetAssetName == targetName)
				{
					resources.push_back(previous);
				}
			}

			continue;
		}

		const auto displayNames = Read_CompositionAnimationDisplayNames(targetName);

		for (const char* source : {asset->pModelAssetId, asset->pAnimationSetAssetId})
		{
			if (nullptr == source)
			{
				continue;
			}

			vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> clips;
			string status;
			const std::filesystem::path path = CRuntimeAssetRoot::Resolve(source);

			if (path.empty() || !Engine::CWModelDecoder::Read_AnimationCatalog(path, clips, status))
			{
				succeeded = false;
				diagnostics += string(source) + ": " + (path.empty() ? "invalid Resources-relative path" : status) +
							   "; previous rows retained. ";

				// 판단 1-2. resources에 넣을 값은 previousResources의 각 항목에서 가져온다.
				for (const auto& previous : previousResources)
				{
					if (previous.strTargetAssetName == targetName && previous.strSourceAssetId == source)
					{
						resources.push_back(previous);
					}
				}

				continue;
			}

			for (const auto& clip : clips)
			{
				COMPOSITION_ANIMATION_RESOURCE resource;
				resource.strTargetAssetName = targetName;
				resource.strModelAssetId = asset->pModelAssetId;
				resource.strSourceAssetId = source;
				resource.strProfileId = targetName;
				resource.strRuntimeClip = clip.name;

				const auto display = displayNames.find(clip.name);
				resource.strDisplayName =
					display == displayNames.end() ? clip.name : display->second + " | " + clip.name;
				resource.fDurationTicks = clip.durationTicks;
				// Match CAnimation's cooked clock, not the package import rate.
				resource.fTicksPerSecond = Engine::CAnimation::COOKED_TICK_RATE;
				resource.iDurationMs = static_cast<uint32_t>(std::clamp(
					std::round(static_cast<double>(resource.fDurationTicks) / resource.fTicksPerSecond * 1000.0),
					1.0,
					static_cast<double>((numeric_limits<uint32_t>::max)())));
				resources.push_back(std::move(resource));
			}
		}
	}

	// Saved authored clips are admitted against the actual selected skeleton and
	// CModel source composition. A missing/invalid document contributes no rows.
	// The native inventory above remains independent of the preview selection.
	if (CAnimationTargetService::Resolve_AssetName() == "Valtan")
	{
		const auto model = CAnimationTargetService::Resolve_Model();
		CBoneAnimationDocument document;
		string status;

		if (model && document.Load("Valtan", *model, status))
		{
			const auto* body = Find_PreviewAsset("Valtan");

			// 판단 2. body의 참조를 얻은 경우에만 멤버 pModelAssetId에 접근한다.
			if (nullptr != body)
			{
				// 판단 2-1. resources에 넣을 값은 document.clips의 각 항목에서 가져온다.
				for (const auto& clip : document.clips)
				{
					COMPOSITION_ANIMATION_RESOURCE row;
					row.strTargetAssetName = row.strProfileId = "Valtan";
					row.strModelAssetId = body->pModelAssetId;
					row.strSourceAssetId = "Data/Animation/Authored/Valtan/Valtan.boneclips.json";
					row.strRuntimeClip = clip.name;
					row.iDurationMs = clip.durationMs;
					row.fTicksPerSecond = Engine::CAnimation::COOKED_TICK_RATE;
					row.fDurationTicks = clip.durationMs * .001f * row.fTicksPerSecond;
					resources.push_back(std::move(row));
				}
			}
		}
		else if (model)
		{
			succeeded = false;
			diagnostics += "Valtan authored clips rejected: " + status;
		}
	}

	if (!Read_WorldAnimationResources(resources, previousResources, diagnostics))
	{
		succeeded = false;
	}

	std::sort(resources.begin(), resources.end(), Compare_AnimationResource);
	outResources = std::move(resources);
	outStatus = std::to_string(outResources.size()) + " animation / World Motion resources. " + diagnostics;

	return succeeded;
}

// m_CompositionAnimationResources 값을 인자 resources에 기록한다. 입력 status와 m_CompositionAnimationResources를 Read_CompositionAnimationResources에 전달한다.
bool_t CAnimation_Tool::Read_CompositionAnimationResources(
	vector<COMPOSITION_ANIMATION_RESOURCE>& resources, string& status) const
{
	m_bCompositionResourcesReadAttempted = true;

	// 같은 이름의 도구 멤버를 다시 호출하지 않도록 공용 문서 읽기 함수를 지정한다.
	const bool result = Client::Read_CompositionAnimationResources(m_CompositionAnimationResources, status);
	resources = m_CompositionAnimationResources;
	m_strCompositionAnimationResourceStatus = status;

	return result;
}

// 변경 내용을 temporary 임시 파일에 쓴 뒤 destination 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t CAnimation_Tool::Save_Events(const shared_ptr<Engine::CModel>& pModel)
{
	string validationStatus;

	// 판단 1. Write_EventsToPath도 m_Events를 사용하므로 먼저 Validate_Events의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Events(pModel, m_Events, validationStatus))
	{
		m_Status = "Save rejected: " + validationStatus;
		return false;
	}

	const std::filesystem::path destination{Get_EventFilePath()};
	error_code directoryError;
	std::filesystem::create_directories(destination.parent_path(), directoryError);

	if (directoryError)
	{
		m_Status = "Save failed to create authoring directory: " + directoryError.message();
		return false;
	}

	std::filesystem::path temporary = destination;
	temporary += L".tmp";
	error_code removeError;
	std::filesystem::remove(temporary, removeError);

	if (removeError)
	{
		m_Status = "Save failed to clear stale temporary file: " + removeError.message();
		return false;
	}

	string transactionStatus;

	if (!Write_EventsToPath(temporary, m_Events, transactionStatus))
	{
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);
		m_Status = "Save failed; previous file preserved: " + transactionStatus;
		return false;
	}

	vector<ANIM_EVENT> staged;
	int32_t sourceVersion = {};

	if (!Load_EventsFromPath(temporary, pModel, staged, sourceVersion, transactionStatus) ||
		EVENT_FILE_VERSION != sourceVersion || !Validate_Events(pModel, staged, transactionStatus) ||
		!Events_AreEqual(staged, m_Events))
	{
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);

		if (transactionStatus.empty())
		{
			transactionStatus = "Animation event round trip changed the document.";
		}

		m_Status = "Save validation failed; previous file preserved: " + transactionStatus;
		return false;
	}

	if (m_bEventSourceBaselineKnown)
	{
		ifstream source(destination, std::ios::binary);
		const string current{std::istreambuf_iterator<char>(source), {}};

		if (!source || source.bad() || current != m_EventSourceBaseline)
		{
			error_code cleanup;
			std::filesystem::remove(temporary, cleanup);
			m_Status = "Animation cues changed externally; the file and current draft were preserved.";
			return false;
		}
	}

	if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		const DWORD errorCode = GetLastError();
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);
		m_Status = "Atomic replace failed; previous file preserved. Win32 error " + std::to_string(errorCode) + ".";
		return false;
	}

	ifstream committed(destination, std::ios::binary);

	m_EventSourceBaseline.assign(std::istreambuf_iterator<char>(committed), {});
	m_bEventSourceBaselineKnown = !committed.bad();
	m_bDirty = false;
	m_Status = "Saved " + std::to_string(m_Events.size()) + " event(s) atomically to " + destination.string();

	return true;
}

// path 경로를 바이너리 스트림 baselineSource으로 열어 읽는다.
bool_t CAnimation_Tool::Load_Events(const shared_ptr<Engine::CModel>& pModel)
{
	const std::filesystem::path path{Get_EventFilePath()};
	vector<ANIM_EVENT> staged;
	int32_t sourceVersion = {};
	string loadStatus;

	// 판단 1. baselineSource도 path를 사용하므로 먼저 Load_EventsFromPath의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Load_EventsFromPath(path, pModel, staged, sourceVersion, loadStatus) ||
		!Validate_Events(pModel, staged, loadStatus))
	{
		m_Status = "Load rejected; current document preserved: " + loadStatus;
		return false;
	}

	ifstream baselineSource(path, std::ios::binary);
	const string baseline{std::istreambuf_iterator<char>(baselineSource), {}};

	if (!baselineSource || baselineSource.bad())
	{
		m_Status = "Could not pin Animation cue source baseline.";
		return false;
	}

	m_EventSourceBaseline = baseline;
	m_bEventSourceBaselineKnown = true;
	m_Events = std::move(staged);
	m_iSelectedEvent = -1;
	/* v3 already stores milliseconds and can be represented by v4 without moving
	any marker. Loading it must not create a false unsaved document that blocks a
	Character Select target change. Only v1/v2 frame conversion is dirty. */
	m_bDirty = sourceVersion < 3;
	m_Status = "Loaded " + std::to_string(m_Events.size()) + " event(s) from " + path.string();

	if (m_bDirty)
	{
		m_Status += " [converted from v" + std::to_string(sourceVersion) + " in memory; review and Save explicitly]";
	}
	else if (sourceVersion < EVENT_FILE_VERSION)
	{
		m_Status += " [legacy source references preserved; the next authored Save writes v6]";
	}

	return true;
}

// 읽기를 중단한 줄 번호를 남기고 이번 호출에서 연 파일을 닫는다.
static bool_t Close_InvalidEventFile(FILE* file, int32_t lineNumber, string& outStatus, const string& message)
{
	fclose(file);
	outStatus = message + " [line " + std::to_string(lineNumber) + "]";

	return false;
}

bool_t CAnimation_Tool::Load_EventsFromPath(
	const std::filesystem::path& path,
	const shared_ptr<Engine::CModel>& pModel,
	vector<ANIM_EVENT>& outEvents,
	int32_t& outSourceVersion,
	string& outStatus) const
{
	outEvents.clear();
	outSourceVersion = {};
	outStatus.clear();

	FILE* file = nullptr;

	if (0 != _wfopen_s(&file, path.c_str(), L"rb") || nullptr == file)
	{
		outStatus = "No event file: " + path.string();
		return false;
	}

	int32_t lineNumber = 1;

	char_t line[4096]{};

	if (nullptr == fgets(line, sizeof(line), file))
	{
		return Close_InvalidEventFile(file, lineNumber, outStatus, "Animation event file is empty.");
	}

	const char_t* cursor = line;
	string magic;
	string versionToken;
	string owner;
	string countToken;
	int32_t version = {};
	int32_t declaredCount = {};

	// 판단 1. staged.reserve 호출은 Read_Token 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Token(cursor, magic) || !Read_Token(cursor, versionToken) || !Read_Quoted(cursor, owner) ||
		!Read_Token(cursor, countToken) || Has_RemainingToken(cursor) || EVENT_FILE_MAGIC != magic ||
		!Parse_Integer(versionToken, version) || !Parse_Integer(countToken, declaredCount) || version < 1 ||
		version > EVENT_FILE_VERSION || declaredCount < 0 || declaredCount > MAX_EVENT_COUNT || owner != m_AssetName)
	{
		return Close_InvalidEventFile(file, lineNumber, outStatus, "Animation event header is invalid.");
	}

	vector<ANIM_EVENT> staged;
	staged.reserve(static_cast<size_t>(declaredCount));

	while (nullptr != fgets(line, sizeof(line), file))
	{
		++lineNumber;

		if (staged.size() >= static_cast<size_t>(declaredCount))
		{
			return Close_InvalidEventFile(file, lineNumber, outStatus, "Animation event row count exceeds the header.");
		}

		const size_t lineLength = strlen(line);

		if (lineLength == sizeof(line) - 1u && '\n' != line[lineLength - 1u] && !feof(file))
		{
			return Close_InvalidEventFile(file, lineNumber, outStatus, "Animation event row is too long.");
		}

		cursor = line;
		string clipName;
		string kindName;

		if (!Read_Quoted(cursor, clipName) || !Read_Token(cursor, kindName))
		{
			return Close_InvalidEventFile(file, lineNumber, outStatus, "Malformed Animation event row.");
		}

		ANIM_EVENT event{};
		event.clipName = clipName;

		if ("HIT" == kindName)
		{
			event.eKind = EVENT_KIND::HIT;
		}
		else if ("CANCEL" == kindName)
		{
			event.eKind = EVENT_KIND::CANCEL;
		}
		else if ("SUPERARMOR" == kindName)
		{
			event.eKind = EVENT_KIND::SUPERARMOR;
		}
		else if ("INVULN" == kindName)
		{
			event.eKind = EVENT_KIND::INVULN;
		}
		else if ("MOVE" == kindName)
		{
			event.eKind = EVENT_KIND::MOVE;
		}
		else if ("SOUND" == kindName)
		{
			event.eKind = EVENT_KIND::SOUND;
		}
		else if ("EFFECT" == kindName)
		{
			event.eKind = EVENT_KIND::EFFECT;

			if (version < 4)
			{
				event.eEffectReferenceKind = EFFECT_REFERENCE_KIND::SOURCE_REFERENCE;
			}
		}
		else if ("SHAKE" == kindName)
		{
			event.eKind = EVENT_KIND::SHAKE;
		}
		else if ("COUNTER" == kindName)
		{
			event.eKind = EVENT_KIND::COUNTER;
		}
		else if ("STAGE" == kindName)
		{
			event.eKind = EVENT_KIND::STAGE;
		}
		else
		{
			return Close_InvalidEventFile(file, lineNumber, outStatus, "Unknown Animation event kind.");
		}

		int32_t startFrame = {};
		int32_t endFrame = {};
		int32_t intervalFrame = {};
		bool_t hasStartFrame = false;
		bool_t hasEndFrame = false;
		bool_t hasStartMs = false;
		bool_t hasEndMs = false;
		bool_t hasEffectReference = false;
		bool_t hasOrientation = false;

		if (1 == version)
		{
			string startToken;
			string endToken;

			if (EVENT_KIND::HIT != event.eKind || !Read_Token(cursor, startToken) || !Read_Token(cursor, endToken) ||
				Has_RemainingToken(cursor) || !Parse_Integer(startToken, startFrame) ||
				!Parse_Integer(endToken, endFrame))
			{
				return Close_InvalidEventFile(file, lineNumber, outStatus, "Invalid v1 Animation HIT row.");
			}

			hasStartFrame = true;
			hasEndFrame = true;
		}
		else
		{
			unordered_set<string> keys;

			while (Has_RemainingToken(cursor))
			{
				string key;
				string value;

				if (!Read_Pair(cursor, key, value) || !keys.insert(key).second)
				{
					return Close_InvalidEventFile(
						file,
						lineNumber,
						outStatus,
						"Malformed or duplicate Animation event field.");
				}

				if ("payload" == key)
				{
					event.sPayload = value;
					continue;
				}

				if ("src" == key)
				{
					if ("orig" != value)
					{
						return Close_InvalidEventFile(file, lineNumber, outStatus, "Unknown Animation event source.");
					}

					event.bImported = true;
					continue;
				}

				if ("effectref" == key)
				{
					if (version < 4 || EVENT_KIND::EFFECT != event.eKind)
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"effectref is only valid for v4-v6 EFFECT rows.");
					}

					if ("source" == value)
					{
						event.eEffectReferenceKind = EFFECT_REFERENCE_KIND::SOURCE_REFERENCE;
					}
					else if ("asset-id" == value || "asset" == value)
					{
						event.eEffectReferenceKind = EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID;
					}
					else
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"Unknown Animation effect reference kind.");
					}

					hasEffectReference = true;
					continue;
				}

				if ("anchor" == key)
				{
					if (version < 5 || EVENT_KIND::EFFECT != event.eKind)
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"anchor is only valid for v5/v6 EFFECT rows.");
					}

					event.sAnchorSlotId = value;
					continue;
				}

				if ("follow" == key)
				{
					if (version < 5 || EVENT_KIND::EFFECT != event.eKind)
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"follow is only valid for v5/v6 EFFECT rows.");
					}

					if ("follow" == value)
					{
						event.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
					}
					else if ("snapshot" == value)
					{
						event.eFollowPolicy = EFFECT_FOLLOW_POLICY::SNAPSHOT;
					}
					else
					{
						return Close_InvalidEventFile(file, lineNumber, outStatus, "Unknown Effect follow policy.");
					}

					continue;
				}

				if ("orientation" == key)
				{
					if (version < 6 || EVENT_KIND::EFFECT != event.eKind)
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"orientation is only valid for v6 EFFECT rows.");
					}

					if ("anchor" == value)
					{
						event.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
					}
					else if ("action_facing" == value)
					{
						event.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ACTION_FACING;
					}
					else
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"Unknown Effect orientation policy.");
					}

					hasOrientation = true;
					continue;
				}

				if ("stop" == key)
				{
					if (version < 5 || EVENT_KIND::EFFECT != event.eKind)
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"stop is only valid for v5/v6 EFFECT rows.");
					}

					if ("natural" == value)
					{
						event.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
					}
					else if ("cue_end" == value)
					{
						event.eStopPolicy = EFFECT_STOP_POLICY::CUE_END;
					}
					else
					{
						return Close_InvalidEventFile(file, lineNumber, outStatus, "Unknown Effect stop policy.");
					}

					continue;
				}

				if (key == "px" || key == "py" || key == "pz" || key == "rx" || key == "ry" || key == "rz" ||
					key == "sx" || key == "sy" || key == "sz")
				{
					if (version < 5 || EVENT_KIND::EFFECT != event.eKind)
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"Effect local transform is only valid in v5/v6.");
					}

					f32_t number = 0.f;

					if (!Parse_Float(value, number))
					{
						return Close_InvalidEventFile(
							file,
							lineNumber,
							outStatus,
							"Animation Effect transform number is invalid.");
					}

					if ("px" == key)
					{
						event.EffectLocalTransform.vPosition.x = number;
					}
					else if ("py" == key)
					{
						event.EffectLocalTransform.vPosition.y = number;
					}
					else if ("pz" == key)
					{
						event.EffectLocalTransform.vPosition.z = number;
					}
					else if ("rx" == key)
					{
						event.EffectLocalTransform.vRotationDegrees.x = number;
					}
					else if ("ry" == key)
					{
						event.EffectLocalTransform.vRotationDegrees.y = number;
					}
					else if ("rz" == key)
					{
						event.EffectLocalTransform.vRotationDegrees.z = number;
					}
					else if ("sx" == key)
					{
						event.EffectLocalTransform.vScale.x = number;
					}
					else if ("sy" == key)
					{
						event.EffectLocalTransform.vScale.y = number;
					}
					else if ("sz" == key)
					{
						event.EffectLocalTransform.vScale.z = number;
					}

					continue;
				}

				int32_t number = {};

				if (!Parse_Integer(value, number))
				{
					return Close_InvalidEventFile(file, lineNumber, outStatus, "Animation event number is invalid.");
				}

				if ("start" == key)
				{
					startFrame = number;
					hasStartFrame = true;
				}
				else if ("end" == key)
				{
					endFrame = number;
					hasEndFrame = true;
				}
				else if ("count" == key)
				{
					event.hit.iRepeatCount = number;
				}
				else if ("interval" == key)
				{
					intervalFrame = number;
				}
				else if ("startms" == key)
				{
					event.iStartMs = number;
					hasStartMs = true;
				}
				else if ("endms" == key)
				{
					event.iEndMs = number;
					hasEndMs = true;
				}
				else if ("rep" == key)
				{
					event.hit.iRepeatCount = number;
				}
				else if ("repms" == key)
				{
					event.hit.iRepeatMs = number;
				}
				else if ("fz" == key)
				{
					event.hit.iFreezeMs = number;
				}
				else if ("fzin" == key)
				{
					event.hit.iFreezeInMs = number;
				}
				else if ("fzout" == key)
				{
					event.hit.iFreezeOutMs = number;
				}
				else if ("push" == key)
				{
					event.hit.iPushMs = number;
				}
				else if ("pushr" == key)
				{
					event.hit.iPushRange = number;
				}
				else if ("area" == key)
				{
					event.hit.iAreaType = number;
				}
				else if ("ar" == key)
				{
					event.hit.iAreaRange = number;
				}
				else if ("aa" == key)
				{
					event.hit.iAreaAngle = number;
				}
				else if ("ah" == key)
				{
					event.hit.iAreaHeight = number;
				}
				else if ("ax" == key)
				{
					event.hit.iAreaOffsetX = number;
				}
				else if ("arem" == key)
				{
					event.hit.iAreaInner = number;
				}
				else if ("maxt" == key)
				{
					event.hit.iMaxTargets = number;
				}
				else
				{
					return Close_InvalidEventFile(file, lineNumber, outStatus, "Unknown Animation event field.");
				}
			}
		}

		if (2 == version)
		{
			if (!hasStartFrame || (Is_Window(event.eKind) && !hasEndFrame))
			{
				return Close_InvalidEventFile(file, lineNumber, outStatus, "v2 Animation event time is missing.");
			}

			if (!hasEndFrame)
			{
				endFrame = startFrame;
			}
		}
		else if (version >= 3)
		{
			if (!hasStartMs || (Is_Window(event.eKind) && !hasEndMs))
			{
				return Close_InvalidEventFile(
					file,
					lineNumber,
					outStatus,
					"Animation event millisecond time is missing.");
			}

			if (!hasEndMs)
			{
				event.iEndMs = event.iStartMs;
			}
		}

		if (version < 3)
		{
			const f32_t tickRate = Get_ClipTickRate(pModel, event.clipName);

			if (2 == version && intervalFrame > 0 && event.hit.iRepeatCount <= 1)
			{
				event.hit.iRepeatCount = (endFrame - startFrame) / intervalFrame + 1;
			}

			if (event.hit.iRepeatCount > 1)
			{
				event.hit.iRepeatMs = intervalFrame > 0
										  ? Frame_To_Ms(intervalFrame, tickRate)
										  : Frame_To_Ms(endFrame - startFrame, tickRate) / (event.hit.iRepeatCount - 1);
				endFrame = startFrame;
			}

			event.iStartMs = Frame_To_Ms(startFrame, tickRate);
			event.iEndMs = Frame_To_Ms(endFrame, tickRate);
		}

		if (event.hit.iRepeatCount < 1)
		{
			event.hit.iRepeatCount = 1;
		}

		if (!Is_Window(event.eKind) && !(EVENT_KIND::EFFECT == event.eKind &&
										 EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID == event.eEffectReferenceKind &&
										 EFFECT_STOP_POLICY::CUE_END == event.eStopPolicy))
		{
			event.iEndMs = event.iStartMs;
		}

		if (3 == version && EVENT_KIND::EFFECT == event.eKind && !hasEffectReference)
		{
			event.eEffectReferenceKind = EFFECT_REFERENCE_KIND::SOURCE_REFERENCE;
		}

		if (version >= 4 && EVENT_KIND::EFFECT == event.eKind && !hasEffectReference)
		{
			// 판단 2. event.bImported에 따라 실행 대상이 갈린다. 이 조건이면 event.eEffectReferenceKind 갱신을 수행하고 반대쪽은
			// Close_InvalidEventFile 호출을 수행한다.
			if (event.bImported)
			{
				event.eEffectReferenceKind = EFFECT_REFERENCE_KIND::SOURCE_REFERENCE;
			}
			else
			{
				return Close_InvalidEventFile(
					file,
					lineNumber,
					outStatus,
					"Authored v4-v6 EFFECT row requires effectref.");
			}
		}

		if (hasOrientation && EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID != event.eEffectReferenceKind)
		{
			return Close_InvalidEventFile(
				file,
				lineNumber,
				outStatus,
				"orientation is only valid for admitted Effect asset rows.");
		}

		if (EVENT_KIND::EFFECT == event.eKind && EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID == event.eEffectReferenceKind &&
			EFFECT_STOP_POLICY::CUE_END == event.eStopPolicy && (!hasEndMs || event.iEndMs <= event.iStartMs))
		{
			return Close_InvalidEventFile(file, lineNumber, outStatus, "cue_end requires endms greater than startms.");
		}

		staged.push_back(std::move(event));
	}

	// 판단 3. outEvents 갱신에 필요한 file의 조건을 먼저 확인한다. 0 != ferror(file)인 경우에는 이 호출을 끝낸다.
	if (0 != ferror(file))
	{
		return Close_InvalidEventFile(file, lineNumber, outStatus, "Animation event file read failed.");
	}

	if (0 != fclose(file))
	{
		outStatus = "Animation event file close failed.";
		return false;
	}

	file = nullptr;

	if (staged.size() != static_cast<size_t>(declaredCount))
	{
		outStatus = "Animation event row count does not match the header.";
		return false;
	}

	outEvents = std::move(staged);
	outSourceVersion = version;

	return true;
}

// 해당 검증에서 처리를 중단할 때 outStatus에 “Could not open temporary Animation Events file.”를 기록하고 해당 요청을 종료한다.
bool_t CAnimation_Tool::Write_EventsToPath(
	const std::filesystem::path& path, const vector<ANIM_EVENT>& events, string& outStatus) const
{
	outStatus.clear();

	FILE* file = nullptr;

	// 판단 1. CAnimation_Tool::Save_Events에서 이 반환값을 받으면 m_Status 값을 갱신한다.
	if (0 != _wfopen_s(&file, path.c_str(), L"wb") || nullptr == file)
	{
		outStatus = "Could not open temporary Animation Events file.";
		return false;
	}

	bool_t writeSucceeded = 0 <= fprintf(
									 file,
									 "%s %d \"%s\" %d\n",
									 EVENT_FILE_MAGIC,
									 EVENT_FILE_VERSION,
									 m_AssetName.c_str(),
									 static_cast<int32_t>(events.size()));

	for (const ANIM_EVENT& event : events)
	{
		const bool_t bAdmittedEffect =
			EVENT_KIND::EFFECT == event.eKind && EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID == event.eEffectReferenceKind;
		const char_t* kindName = Kind_Name(event.eKind);

		if (EVENT_KIND::HIT == event.eKind)
		{
			const HIT_PARAMS& hit = event.hit;
			writeSucceeded = writeSucceeded && 0 <= fprintf(
														file,
														"\"%s\" %s startms=%d endms=%d rep=%d repms=%d "
														"fz=%d fzin=%d fzout=%d push=%d pushr=%d "
														"area=%d ar=%d aa=%d ah=%d ax=%d arem=%d maxt=%d%s\n",
														event.clipName.c_str(),
														kindName,
														event.iStartMs,
														event.iEndMs,
														hit.iRepeatCount,
														hit.iRepeatMs,
														hit.iFreezeMs,
														hit.iFreezeInMs,
														hit.iFreezeOutMs,
														hit.iPushMs,
														hit.iPushRange,
														hit.iAreaType,
														hit.iAreaRange,
														hit.iAreaAngle,
														hit.iAreaHeight,
														hit.iAreaOffsetX,
														hit.iAreaInner,
														hit.iMaxTargets,
														event.bImported ? " src=orig" : "");
		}
		else if (Is_Window(event.eKind))
		{
			writeSucceeded = writeSucceeded && 0 <= fprintf(
														file,
														"\"%s\" %s startms=%d endms=%d payload=\"%s\"%s\n",
														event.clipName.c_str(),
														kindName,
														event.iStartMs,
														event.iEndMs,
														event.sPayload.c_str(),
														event.bImported ? " src=orig" : "");
		}
		else if (EVENT_KIND::EFFECT == event.eKind)
		{
			if (EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID == event.eEffectReferenceKind)
			{
				writeSucceeded =
					writeSucceeded &&
					0 <= fprintf(
							 file,
							 "\"%s\" %s startms=%d endms=%d payload=\"%s\" "
							 "effectref=asset anchor=\"%s\" follow=%s orientation=%s stop=%s "
							 "px=%.9g py=%.9g pz=%.9g rx=%.9g ry=%.9g rz=%.9g "
							 "sx=%.9g sy=%.9g sz=%.9g%s\n",
							 event.clipName.c_str(),
							 kindName,
							 event.iStartMs,
							 event.iEndMs,
							 event.sPayload.c_str(),
							 event.sAnchorSlotId.c_str(),
							 EFFECT_FOLLOW_POLICY::FOLLOW == event.eFollowPolicy ? "follow" : "snapshot",
							 EFFECT_ORIENTATION_POLICY::ANCHOR == event.eOrientationPolicy ? "anchor" : "action_facing",
							 EFFECT_STOP_POLICY::NATURAL == event.eStopPolicy ? "natural" : "cue_end",
							 event.EffectLocalTransform.vPosition.x,
							 event.EffectLocalTransform.vPosition.y,
							 event.EffectLocalTransform.vPosition.z,
							 event.EffectLocalTransform.vRotationDegrees.x,
							 event.EffectLocalTransform.vRotationDegrees.y,
							 event.EffectLocalTransform.vRotationDegrees.z,
							 event.EffectLocalTransform.vScale.x,
							 event.EffectLocalTransform.vScale.y,
							 event.EffectLocalTransform.vScale.z,
							 event.bImported ? " src=orig" : "");
			}
			else
			{
				writeSucceeded = writeSucceeded && 0 <= fprintf(
															file,
															"\"%s\" %s startms=%d payload=\"%s\" "
															"effectref=source%s\n",
															event.clipName.c_str(),
															kindName,
															event.iStartMs,
															event.sPayload.c_str(),
															event.bImported ? " src=orig" : "");
			}
		}
		else
		{
			writeSucceeded = writeSucceeded && 0 <= fprintf(
														file,
														"\"%s\" %s startms=%d payload=\"%s\"%s\n",
														event.clipName.c_str(),
														kindName,
														event.iStartMs,
														event.sPayload.c_str(),
														event.bImported ? " src=orig" : "");
		}
	}

	const bool_t flushSucceeded = 0 == fflush(file);
	const bool_t commitSucceeded = flushSucceeded && 0 == _commit(_fileno(file));
	const bool_t closeSucceeded = 0 == fclose(file);

	if (!writeSucceeded || !flushSucceeded || !commitSucceeded || !closeSucceeded)
	{
		outStatus = "Could not flush Animation Events temporary file.";
		return false;
	}

	return true;
}

// pModel->Get_AnimationName에 index를 인자로 전달한다.
bool_t CAnimation_Tool::Validate_Events(
	const shared_ptr<Engine::CModel>& pModel, const vector<ANIM_EVENT>& events, string& outStatus) const
{
	outStatus.clear();

	// 판단 1. pModel의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel || m_AssetName.empty() || events.size() > static_cast<size_t>(MAX_EVENT_COUNT))
	{
		outStatus = "Animation event document header is invalid.";
		return false;
	}

	for (const ANIM_EVENT& event : events)
	{
		const bool_t bAdmittedEffect =
			EVENT_KIND::EFFECT == event.eKind && EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID == event.eEffectReferenceKind;
		bool_t hasClip = false;

		for (uint32_t index = 0; index < pModel->Get_NumAnimations(); ++index)
		{
			const char_t* clipName = pModel->Get_AnimationName(index);

			if (nullptr != clipName && event.clipName == clipName)
			{
				hasClip = true;
				break;
			}
		}

		if (!hasClip || !Is_SafeQuotedText(event.clipName) || !Is_SafeQuotedText(event.sPayload) ||
			event.iStartMs < 0 || event.iEndMs < event.iStartMs ||
			(!Is_Window(event.eKind) && event.iEndMs != event.iStartMs &&
			 !(bAdmittedEffect && EFFECT_STOP_POLICY::CUE_END == event.eStopPolicy)) ||
			ETOI(event.eKind) < 0 || ETOI(event.eKind) >= ETOI(EVENT_KIND::END))
		{
			outStatus = "Animation event clip, time, kind, or payload is invalid.";
			return false;
		}

		if (EVENT_KIND::HIT == event.eKind &&
			(event.hit.iRepeatCount < 1 || event.hit.iRepeatCount > 1024 || event.hit.iRepeatMs < 0))
		{
			outStatus = "Animation HIT repeat contract is invalid.";
			return false;
		}

		if (EVENT_KIND::EFFECT == event.eKind)
		{
			if (EFFECT_REFERENCE_KIND::NONE == event.eEffectReferenceKind)
			{
				outStatus = "Animation EFFECT row has no reference kind.";
				return false;
			}

			if (EFFECT_REFERENCE_KIND::EFFECT_ASSET_ID == event.eEffectReferenceKind)
			{
				const EFFECT_TRANSFORM_DESC& local = event.EffectLocalTransform;

				// 판단 2. local.vPosition.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				// 실패 조건 1. 효과가 등록된 자산이고 부착 위치와 정책이 정의된 경우에만 재생할 수 있다.
				// 실패 조건 2. 로컬 변환의 수치와 종료 정책의 조합까지 확인한다. 어느 조건이 깨져도 해당 큐를 승인하지 않는다.
				if (!CEffectCatalog::Contains(event.sPayload) || event.sAnchorSlotId.empty() ||
					!Is_SafeQuotedText(event.sAnchorSlotId) || EFFECT_FOLLOW_POLICY::END == event.eFollowPolicy ||
					EFFECT_ORIENTATION_POLICY::END == event.eOrientationPolicy ||
					(EFFECT_ORIENTATION_POLICY::ACTION_FACING == event.eOrientationPolicy &&
					 "root" != event.sAnchorSlotId) ||
					EFFECT_STOP_POLICY::END == event.eStopPolicy || !std::isfinite(local.vPosition.x) ||
					!std::isfinite(local.vPosition.y) || !std::isfinite(local.vPosition.z) ||
					!std::isfinite(local.vRotationDegrees.x) || !std::isfinite(local.vRotationDegrees.y) ||
					!std::isfinite(local.vRotationDegrees.z) || !std::isfinite(local.vScale.x) ||
					!std::isfinite(local.vScale.y) || !std::isfinite(local.vScale.z) || local.vScale.x <= 0.f ||
					local.vScale.y <= 0.f || local.vScale.z <= 0.f ||
					(EFFECT_STOP_POLICY::CUE_END == event.eStopPolicy && event.iEndMs <= event.iStartMs))
				{
					outStatus = "Admitted Effect cue ID, anchor, policy, or local transform is invalid.";
					return false;
				}
			}
		}
		else if (EFFECT_REFERENCE_KIND::NONE != event.eEffectReferenceKind)
		{
			outStatus = "Only Animation EFFECT rows may carry an effect reference.";
			return false;
		}
	}

	return true;
}

bool_t CAnimation_Tool::Is_SameHit(const HIT_PARAMS& a, const HIT_PARAMS& b)
{
	return a.iRepeatCount == b.iRepeatCount && a.iRepeatMs == b.iRepeatMs && a.iFreezeMs == b.iFreezeMs &&
		   a.iFreezeInMs == b.iFreezeInMs && a.iFreezeOutMs == b.iFreezeOutMs && a.iPushMs == b.iPushMs &&
		   a.iPushRange == b.iPushRange && a.iAreaType == b.iAreaType && a.iAreaRange == b.iAreaRange &&
		   a.iAreaAngle == b.iAreaAngle && a.iAreaHeight == b.iAreaHeight && a.iAreaOffsetX == b.iAreaOffsetX &&
		   a.iAreaInner == b.iAreaInner && a.iMaxTargets == b.iMaxTargets;
}

static bool_t Is_SameEffectTransform(const EFFECT_TRANSFORM_DESC& a, const EFFECT_TRANSFORM_DESC& b)
{
	return a.vPosition.x == b.vPosition.x && a.vPosition.y == b.vPosition.y && a.vPosition.z == b.vPosition.z &&
		   a.vRotationDegrees.x == b.vRotationDegrees.x && a.vRotationDegrees.y == b.vRotationDegrees.y &&
		   a.vRotationDegrees.z == b.vRotationDegrees.z && a.vScale.x == b.vScale.x && a.vScale.y == b.vScale.y &&
		   a.vScale.z == b.vScale.z;
}

bool_t CAnimation_Tool::Events_AreEqual(const vector<ANIM_EVENT>& left, const vector<ANIM_EVENT>& right) const
{
	// 판단 1. left.size() 값이 right.size()와 다른 경우 false를 반환한다.
	if (left.size() != right.size())
	{
		return false;
	}

	for (size_t index = 0; index < left.size(); ++index)
	{
		const ANIM_EVENT& a = left[index];
		const ANIM_EVENT& b = right[index];

		if (a.clipName != b.clipName || a.eKind != b.eKind || a.iStartMs != b.iStartMs || a.iEndMs != b.iEndMs ||
			a.sPayload != b.sPayload || a.eEffectReferenceKind != b.eEffectReferenceKind ||
			a.sAnchorSlotId != b.sAnchorSlotId || a.eFollowPolicy != b.eFollowPolicy ||
			a.eOrientationPolicy != b.eOrientationPolicy || a.eStopPolicy != b.eStopPolicy ||
			!Is_SameEffectTransform(a.EffectLocalTransform, b.EffectLocalTransform) || a.bImported != b.bImported ||
			!Is_SameHit(a.hit, b.hit))
		{
			return false;
		}
	}

	return true;
}

// m_SkillRef에 보관한 항목을 비운다. idToken가 "hit"인 분기에서는 bCurrentHasDetail에 true를 기록한다.
bool_t CAnimation_Tool::Load_SkillReference()
{
	m_SkillRef.clear();

	const string path = Get_SkillReferencePath();

	FILE* pFile = nullptr;

	if (0 != fopen_s(&pFile, path.c_str(), "r") || nullptr == pFile)
	{
		return false;
	}

	char_t szLine[2048]{};

	if (nullptr == fgets(szLine, sizeof(szLine), pFile))
	{
		fclose(pFile);
		return false;
	}

	const char_t* p = szLine;
	string magic, versionToken, owner, countToken;

	// 판단 1. Read_Token도 p를 사용하므로 먼저 Read_Token의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Token(p, magic) || !Read_Token(p, versionToken) || !Read_Quoted(p, owner) || !Read_Token(p, countToken) ||
		magic != "LOSTARK_SKILL_TIMING")
	{
		fclose(pFile);
		return false;
	}

	/* Set once the row being read gets a hit line of its own, so the windows read
	off the skill line are only a stand-in for v1 files. */
	bool_t bCurrentHasDetail = false;

	while (nullptr != fgets(szLine, sizeof(szLine), pFile))
	{
		p = szLine;

		string idToken, name;

		if (!Read_Token(p, idToken))
		{
			continue;
		}

		/* A v2 "hit" continuation line details the skill line above it. v1 files
		have none, and an older build drops them because they carry no quoted
		name where it expects one. */
		if (("hit" == idToken || "shape" == idToken) && !m_SkillRef.empty())
		{
			const bool_t bShape = "shape" == idToken;

			if (!bCurrentHasDetail)
			{
				bCurrentHasDetail = true;
				m_SkillRef.back().hits.clear();
			}

			SKILL_HIT hit{};
			hit.bTimed = !bShape;
			HIT_PARAMS& hp = hit.hit;

			string key, value;

			while (Read_Pair(p, key, value))
			{
				const int32_t v = atoi(value.c_str());

				if ("t" == key)
				{
					hit.iTimeMs = v;
				}
				else if ("w" == key)
				{
					hit.iWidthMs = v;
				}
				else if ("timed" == key)
				{
					hit.bTimed = (0 != v);
				}
				else if ("rep" == key)
				{
					hp.iRepeatCount = v;
				}
				else if ("repms" == key)
				{
					hp.iRepeatMs = v;
				}
				else if ("fz" == key)
				{
					hp.iFreezeMs = v;
				}
				else if ("fzin" == key)
				{
					hp.iFreezeInMs = v;
				}
				else if ("fzout" == key)
				{
					hp.iFreezeOutMs = v;
				}
				else if ("push" == key)
				{
					hp.iPushMs = v;
				}
				else if ("pushr" == key)
				{
					hp.iPushRange = v;
				}
				else if ("area" == key)
				{
					hp.iAreaType = v;
				}
				else if ("ar" == key)
				{
					hp.iAreaRange = v;
				}
				else if ("aa" == key)
				{
					hp.iAreaAngle = v;
				}
				else if ("ah" == key)
				{
					hp.iAreaHeight = v;
				}
				else if ("ax" == key)
				{
					hp.iAreaOffsetX = v;
				}
				else if ("arem" == key)
				{
					hp.iAreaInner = v;
				}
				else if ("maxt" == key)
				{
					hp.iMaxTargets = v;
				}
				else if ("pks" == key)
				{
					hit.sSourceKeys = value;
				}
			}

			if (hp.iRepeatCount < 1)
			{
				hp.iRepeatCount = 1;
			}

			if (bShape)
			{
				bool_t bDuplicate = false;

				for (const SKILL_HIT& other : m_SkillRef.back().hits)
				{
					const HIT_PARAMS& op = other.hit;

					if (!other.bTimed && op.iAreaType == hp.iAreaType && op.iAreaRange == hp.iAreaRange &&
						op.iAreaAngle == hp.iAreaAngle && op.iAreaHeight == hp.iAreaHeight &&
						op.iAreaOffsetX == hp.iAreaOffsetX && op.iAreaInner == hp.iAreaInner &&
						op.iMaxTargets == hp.iMaxTargets && op.iRepeatCount == hp.iRepeatCount &&
						op.iRepeatMs == hp.iRepeatMs && op.iFreezeMs == hp.iFreezeMs &&
						op.iFreezeInMs == hp.iFreezeInMs && op.iFreezeOutMs == hp.iFreezeOutMs &&
						op.iPushMs == hp.iPushMs && op.iPushRange == hp.iPushRange)
					{
						bDuplicate = true;
						break;
					}
				}

				if (bDuplicate)
				{
					continue;
				}
			}

			m_SkillRef.back().hits.push_back(hit);
			continue;
		}

		if (!Read_Quoted(p, name))
		{
			continue;
		}

		SKILL_TIMING row{};
		row.iSkillId = atoi(idToken.c_str());
		row.name = name;

		/* v1 has no hit lines, so its windows stand in as bare hits with no combat
		detail. A following hit line replaces them. */
		string key, value;

		while (Read_Pair(p, key, value))
		{
			if ("sa" == key)
			{
				row.iSuperArmor = atoi(value.c_str());
			}
			else if ("move" == key)
			{
				row.iMoveSpeed = atoi(value.c_str());
			}
			else if ("base" == key)
			{
				row.iBaseSkillId = atoi(value.c_str());
			}
			else if ("hits" == key)
			{
				/* value is "a-b,c-d": comma-separated second windows. */
				size_t start = 0;

				while (start <= value.size())
				{
					const size_t comma = value.find(',', start);
					const string span = value.substr(start, string::npos == comma ? string::npos : comma - start);

					const size_t dash = span.find('-');

					if (string::npos != dash)
					{
						const f32_t a = static_cast<f32_t>(atof(span.substr(0, dash).c_str()));
						const f32_t b = static_cast<f32_t>(atof(span.substr(dash + 1).c_str()));

						SKILL_HIT hit{};
						hit.iTimeMs = static_cast<int32_t>(a * 1000.f + 0.5f);
						hit.iWidthMs = static_cast<int32_t>((b - a) * 1000.f + 0.5f);
						row.hits.push_back(hit);
					}

					if (string::npos == comma)
					{
						break;
					}

					start = comma + 1;
				}
			}
		}

		m_SkillRef.push_back(row);
		bCurrentHasDetail = false;
	}

	fclose(pFile);

	return true;
}

// m_ClipMap에 보관한 항목을 비운다. key가 "name"인 분기에서는 info.name에 value를 기록한다.
bool_t CAnimation_Tool::Load_ClipMap()
{
	m_ClipMap.clear();

	const string path = Get_ClipMapPath();

	FILE* pFile = nullptr;

	if (0 != fopen_s(&pFile, path.c_str(), "r") || nullptr == pFile)
	{
		return false;
	}

	char_t szLine[1024]{};

	if (nullptr == fgets(szLine, sizeof(szLine), pFile))
	{
		fclose(pFile);
		return false;
	}

	const char_t* p = szLine;
	string magic, versionToken, owner, countToken;

	// 판단 1. Read_Quoted도 p를 사용하므로 먼저 Read_Token의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Token(p, magic) || !Read_Token(p, versionToken) || !Read_Quoted(p, owner) || !Read_Token(p, countToken) ||
		magic != "LOSTARK_CLIP_MAP")
	{
		fclose(pFile);
		return false;
	}

	while (nullptr != fgets(szLine, sizeof(szLine), pFile))
	{
		p = szLine;

		string clip;

		if (!Read_Quoted(p, clip))
		{
			continue;
		}

		CLIP_INFO info{};
		string key, value;

		while (Read_Pair(p, key, value))
		{
			if ("skill" == key)
			{
				info.iSkillId = atoi(value.c_str());
			}
			else if ("name" == key)
			{
				info.name = value;
			}
		}

		m_ClipMap[clip] = info;
	}

	fclose(pFile);

	return true;
}

// m_ClipNotify에 보관한 항목을 비운다. key가 "asset"인 분기에서는 row.sAsset에 value를 기록한다.
bool_t CAnimation_Tool::Load_ClipNotify()
{
	m_ClipNotify.clear();

	const string path = Get_ClipNotifyPath();

	FILE* pFile = nullptr;

	if (0 != fopen_s(&pFile, path.c_str(), "r") || nullptr == pFile)
	{
		return false;
	}

	char_t szLine[2048]{};

	if (nullptr == fgets(szLine, sizeof(szLine), pFile))
	{
		fclose(pFile);
		return false;
	}

	const char_t* p = szLine;
	string magic, versionToken, owner, countToken;

	if (!Read_Token(p, magic) || !Read_Token(p, versionToken) || !Read_Quoted(p, owner) || !Read_Token(p, countToken) ||
		magic != "LOSTARK_ANIM_NOTIFY")
	{
		fclose(pFile);
		return false;
	}

	vector<NOTIFY_ROW>* pCurrent = nullptr;

	while (nullptr != fgets(szLine, sizeof(szLine), pFile))
	{
		p = szLine;

		/* A clip header opens with a quoted name; its rows start with "n". */
		string token;
		const char_t* pProbe = p;

		if (Read_Quoted(pProbe, token))
		{
			pCurrent = &m_ClipNotify[token];

			/* The header also carries the clip's own length, which the chain
			offsets are summed from. */
			string hkey, hvalue;

			while (Read_Pair(pProbe, hkey, hvalue))
			{
				if ("len" == hkey)
				{
					m_ClipLength[token] = static_cast<f32_t>(atof(hvalue.c_str()));
				}
			}

			continue;
		}

		// 판단 1. Read_Pair도 p를 사용하므로 먼저 Read_Token의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Read_Token(p, token) || "n" != token || nullptr == pCurrent)
		{
			continue;
		}

		NOTIFY_ROW row{};
		bool_t bKnown = false;

		string key, value;

		while (Read_Pair(p, key, value))
		{
			if ("t" == key)
			{
				row.fTime = static_cast<f32_t>(atof(value.c_str()));
			}
			else if ("d" == key)
			{
				row.fDuration = static_cast<f32_t>(atof(value.c_str()));
			}
			else if ("asset" == key)
			{
				row.sAsset = value;
			}
			else if ("label" == key)
			{
				row.sLabel = value;
			}
			else if ("kind" == key)
			{
				bKnown = true;

				if ("HIT" == value)
				{
					row.eKind = EVENT_KIND::HIT;
				}
				else if ("CANCEL" == value)
				{
					row.eKind = EVENT_KIND::CANCEL;
				}
				else if ("SUPERARMOR" == value)
				{
					row.eKind = EVENT_KIND::SUPERARMOR;
				}
				else if ("COUNTER" == value)
				{
					row.eKind = EVENT_KIND::COUNTER;
				}
				else if ("SOUND" == value)
				{
					row.eKind = EVENT_KIND::SOUND;
				}
				else if ("EFFECT" == value)
				{
					row.eKind = EVENT_KIND::EFFECT;
				}
				else if ("SHAKE" == value)
				{
					row.eKind = EVENT_KIND::SHAKE;
				}
				else if ("STAGE" == value)
				{
					row.eKind = EVENT_KIND::STAGE;
				}
				else
				{
					bKnown = false;
				}
			}
		}

		if (bKnown)
		{
			pCurrent->push_back(row);
		}
	}

	fclose(pFile);

	return true;
}

bool_t CAnimation_Tool::Load_ClipSeq()
{
	m_ClipSeqs.clear();
	m_ClipChainCounts.clear();

	const string path = Get_ClipSeqPath();

	FILE* pFile = nullptr;

	if (0 != fopen_s(&pFile, path.c_str(), "r") || nullptr == pFile)
	{
		return false;
	}

	char_t szLine[2048]{};

	if (nullptr == fgets(szLine, sizeof(szLine), pFile))
	{
		fclose(pFile);
		return false;
	}

	const char_t* p = szLine;
	string magic, versionToken, owner, countToken;

	// 판단 1. Read_Token도 p를 사용하므로 먼저 Read_Token의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Token(p, magic) || !Read_Token(p, versionToken) || !Read_Quoted(p, owner) || !Read_Token(p, countToken) ||
		magic != "LOSTARK_CLIP_SEQ")
	{
		fclose(pFile);
		return false;
	}

	while (nullptr != fgets(szLine, sizeof(szLine), pFile))
	{
		p = szLine;

		string idToken, name;

		if (!Read_Token(p, idToken) || !Read_Quoted(p, name))
		{
			continue;
		}

		CLIP_SEQ seq{};
		seq.iSkillId = atoi(idToken.c_str());
		seq.name = name;

		string key, value;

		while (Read_Pair(p, key, value))
		{
			if ("seq" == key)
			{
				seq.iSeqIndex = atoi(value.c_str());
			}
			else if ("mode" == key)
			{
				seq.sMode = value;
			}
			else if ("clips" == key)
			{
				/* comma separated, in playback order */
				size_t start = 0;

				while (start <= value.size())
				{
					const size_t comma = value.find(',', start);
					const string one = value.substr(start, string::npos == comma ? string::npos : comma - start);

					if (!one.empty())
					{
						seq.clips.push_back(one);
					}

					if (string::npos == comma)
					{
						break;
					}

					start = comma + 1;
				}
			}
		}

		/* 클립이 하나뿐인 체인도 저장한다. 실제 스킬이 그 클립을 재생하며
		런타임도 같은 파일을 읽는다. */
		if (!seq.clips.empty())
		{
			m_ClipSeqs.push_back(seq);
		}
	}

	for (const CLIP_SEQ& seq : m_ClipSeqs)
	{
		for (const string& clip : seq.clips)
		{
			++m_ClipChainCounts[clip];
		}
	}

	fclose(pFile);
	Load_ClipCuts();

	return true;
}

// m_AssetName의 .clipcuts 파일에서 시퀀스별 컷을 읽고, 항목 수가 현재 클립 수와 일치하는 시퀀스에만 적용한다.
void CAnimation_Tool::Load_ClipCuts()
{
	const string path = CProjectDataRoot::Resolve(
							filesystem::path(L"Animation/Reference") / filesystem::path(m_AssetName) /
							filesystem::path(m_AssetName + ".clipcuts"))
							.string();

	FILE* pFile = nullptr;

	if (0 != fopen_s(&pFile, path.c_str(), "r") || nullptr == pFile)
	{
		return;
	}

	char_t szLine[2048]{};

	if (nullptr == fgets(szLine, sizeof(szLine), pFile))
	{
		fclose(pFile);
		return;
	}

	const char_t* p = szLine;
	string magic, versionToken, owner, countToken;

	if (!Read_Token(p, magic) || !Read_Token(p, versionToken) || !Read_Quoted(p, owner) || !Read_Token(p, countToken) ||
		magic != "LOSTARK_CLIP_CUTS")
	{
		fclose(pFile);
		return;
	}

	map<pair<int32_t, int32_t>, vector<f32_t>> cutsBySequence;

	while (nullptr != fgets(szLine, sizeof(szLine), pFile))
	{
		p = szLine;
		string idToken;

		// 판단 1. Read_Pair도 p를 사용하므로 먼저 Read_Token의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Read_Token(p, idToken))
		{
			continue;
		}

		int32_t iSeqIndex = 0;
		vector<f32_t> cuts;
		string key, value;

		while (Read_Pair(p, key, value))
		{
			if ("seq" == key)
			{
				iSeqIndex = atoi(value.c_str());
			}
			else if ("cuts" == key)
			{
				size_t start = 0;

				while (start <= value.size())
				{
					const size_t comma = value.find(',', start);
					const string one = value.substr(start, string::npos == comma ? string::npos : comma - start);

					if (!one.empty())
					{
						cuts.push_back(static_cast<f32_t>(atof(one.c_str())));
					}

					if (string::npos == comma)
					{
						break;
					}

					start = comma + 1;
				}
			}
		}

		if (!cuts.empty())
		{
			cutsBySequence[{atoi(idToken.c_str()), iSeqIndex}] = std::move(cuts);
		}
	}

	fclose(pFile);

	for (CLIP_SEQ& seq : m_ClipSeqs)
	{
		const auto found = cutsBySequence.find({seq.iSkillId, seq.iSeqIndex});

		if (cutsBySequence.end() != found && found->second.size() == seq.clips.size())
		{
			seq.cuts = found->second;
		}
	}
}

// m_ClipNotify.end() 값이 it와 같은 경우 0을 반환한다. 0 값을 인자 iShapedHits에 기록한다. evt 항목을 m_Events 끝에 추가해 수집한 순서를 보존한다.
int32_t CAnimation_Tool::Import_Notifies(const char_t* pClipName, f32_t fTickRate, int32_t& iShapedHits)
{
	iShapedHits = 0;

	const auto it = m_ClipNotify.find(pClipName);

	// 판단 1. m_ClipNotify의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (m_ClipNotify.end() == it)
	{
		return 0;
	}

	/* Drop only what a previous import put here so hand-authored rows survive. */
	for (auto e = m_Events.begin(); e != m_Events.end();)
	{
		e = (e->bImported && e->clipName == pClipName) ? m_Events.erase(e) : e + 1;
	}

	const SKILL_TIMING* pRef = m_bImportKind[ETOI(EVENT_KIND::HIT)] ? Find_ReferenceRow(pClipName) : nullptr;
	int32_t iHitOrdinal = nullptr != pRef ? Count_PrecedingChainHits(pClipName) : 0;

	int32_t iAdded = 0;

	// 판단 2. m_Events에 넣을 값은 it->second의 각 항목에서 가져온다.
	for (const NOTIFY_ROW& row : it->second)
	{
		if (!m_bImportKind[ETOI(row.eKind)])
		{
			continue;
		}

		ANIM_EVENT evt{};
		evt.clipName = pClipName;
		evt.eKind = row.eKind;

		if (EVENT_KIND::EFFECT == evt.eKind)
		{
			evt.eEffectReferenceKind = EFFECT_REFERENCE_KIND::SOURCE_REFERENCE;
		}

		evt.bImported = true;
		evt.iStartMs = static_cast<int32_t>(row.fTime * 1000.f + 0.5f);
		evt.iEndMs =
			Is_Window(row.eKind) ? evt.iStartMs + static_cast<int32_t>(row.fDuration * 1000.f + 0.5f) : evt.iStartMs;
		/* Point kinds name what they fire; a window instead carries the game's
		note on what it is for, which is the only thing distinguishing a move
		cancel from a dodge cancel. */
		evt.sPayload = Is_Window(row.eKind) ? row.sLabel : row.sAsset;

		/* The game spawns the same particle from several attach points; for
		authoring those collapse to one row. */
		bool_t bDuplicate = false;

		for (const ANIM_EVENT& other : m_Events)
		{
			if (other.bImported && other.clipName == evt.clipName && other.eKind == evt.eKind &&
				other.iStartMs == evt.iStartMs && other.iEndMs == evt.iEndMs && other.sPayload == evt.sPayload)
			{
				bDuplicate = true;
				break;
			}
		}

		if (bDuplicate)
		{
			continue;
		}

		if (EVENT_KIND::HIT == evt.eKind && nullptr != pRef)
		{
			const int32_t iLast = static_cast<int32_t>(pRef->hits.size()) - 1;
			const SKILL_HIT& src = pRef->hits[iHitOrdinal < iLast ? iHitOrdinal : iLast];
			++iHitOrdinal;

			if (src.hit.iAreaType > 0)
			{
				evt.hit = src.hit;
				++iShapedHits;
			}
		}

		m_Events.push_back(evt);
		++iAdded;
	}

	m_iSelectedEvent = -1;
	m_bDirty = true;

	return iAdded;
}

// CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
string CAnimation_Tool::Get_EventFilePath() const
{
	return CProjectDataRoot::Resolve(
			   filesystem::path(L"Animation/Authored") / filesystem::path(m_AssetName) /
			   filesystem::path(m_AssetName + ".animevents"))
		.string();
}

// CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
string CAnimation_Tool::Get_SkillReferencePath() const
{
	return CProjectDataRoot::Resolve(
			   filesystem::path(L"Animation/Reference") / filesystem::path(m_AssetName) /
			   filesystem::path(m_AssetName + ".skilltiming"))
		.string();
}

// CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
string CAnimation_Tool::Get_ClipMapPath() const
{
	return CProjectDataRoot::Resolve(
			   filesystem::path(L"Animation/Reference") / filesystem::path(m_AssetName) /
			   filesystem::path(m_AssetName + ".clipmap"))
		.string();
}

// CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
string CAnimation_Tool::Get_ClipNotifyPath() const
{
	return CProjectDataRoot::Resolve(
			   filesystem::path(L"Animation/Reference") / filesystem::path(m_AssetName) /
			   filesystem::path(m_AssetName + ".animnotify"))
		.string();
}

// CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
string CAnimation_Tool::Get_ClipSeqPath() const
{
	return CProjectDataRoot::Resolve(
			   filesystem::path(L"Animation/Reference") / filesystem::path(m_AssetName) /
			   filesystem::path(m_AssetName + ".clipseq"))
		.string();
}

NS_END
