#include "WorldGameplayDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include <charconv>
#include <cctype>

static constexpr const char_t* SCHEMA = "lostark.world-gameplay";
static constexpr uint32_t FORMAT_VERSION = 6;
static constexpr uint32_t MAX_NPC_WAYPOINT_COUNT = 64;
static constexpr uint32_t MAX_NPC_ACTION_COUNT = 32;
static constexpr uint32_t MAX_NPC_TIME_MS = 600000;

// 대표 호출 위치 · CWorldGameplayDocument::Load
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
static bool_t Is_IntegerNumber(const DATA_JSON_VALUE* value)
{
	return nullptr != value && value->Is_Number() && std::isfinite(value->Get_Number()) &&
		   std::floor(value->Get_Number()) == value->Get_Number();
}

// 대표 호출 위치 · CWorldGameplayDocument::Load
static bool_t Is_ExactObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	// 판단 1. keys의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	if (!value.Is_Object() || value.Get_Object().size() != keys.size())
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});
}

/* Is_ExactObject plus keys that may be absent. A document written
	   before an optional field existed stays readable, and a key outside
	   both lists is still rejected. */
// 호출 위치 · CWorldGameplayDocument::Load
// value가 JSON 객체가 아닌 경우 false를 반환한다. key로 지정한 JSON 값을 객체 형식으로 읽는다.
static bool_t Is_ExactObjectWithOptional(
	const DATA_JSON_VALUE& value,
	const initializer_list<const char_t*> required,
	const initializer_list<const char_t*> optional)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Object())
	{
		return false;
	}

	if (!std::all_of(
			required.begin(),
			required.end(),
			[&value](const char_t* key)
			{
				return nullptr != value.Find(key);
			}))
	{
		return false;
	}

	size_t allowed = required.size();

	for (const char_t* key : optional)
	{
		if (nullptr != value.Find(key))
		{
			++allowed;
		}
	}

	return value.Get_Object().size() == allowed;
}

// 대표 호출 위치 · CWorldGameplayDocument::Load (outPosition에 record.position 전달)
// JSON 항목에서 숫자 값을 읽어 outPosition에 기록한다.
static bool_t Read_Position(const DATA_JSON_VALUE* value, float3_t& outPosition)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 3u != value->Get_Array().size())
	{
		return false;
	}

	const auto& values = value->Get_Array();

	if (!values[0].Is_Number() || !values[1].Is_Number() || !values[2].Is_Number())
	{
		return false;
	}

	outPosition = float3_t(
		static_cast<f32_t>(values[0].Get_Number()),
		static_cast<f32_t>(values[1].Get_Number()),
		static_cast<f32_t>(values[2].Get_Number()));

	return true;
}

// 호출 위치 · CWorldGameplayDocument::Load (outExtents에 record.halfExtents 전달)
// Read_Position에서 value, outExtents를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
static bool_t Read_PositiveExtents(const DATA_JSON_VALUE* value, float3_t& outExtents)
{
	// 판단 1. std::isfinite도 outExtents를 사용하므로 먼저 Read_Position의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Position(value, outExtents))
	{
		return false;
	}

	return std::isfinite(outExtents.x) && std::isfinite(outExtents.y) && std::isfinite(outExtents.z) &&
		   outExtents.x > 0.f && outExtents.y > 0.f && outExtents.z > 0.f && outExtents.x <= 1000.f &&
		   outExtents.y <= 1000.f && outExtents.z <= 1000.f;
}

// 대표 호출 위치 · CWorldGameplayDocument::Is_Valid
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool_t Is_ValidStableId(const string& value, const size_t maximum = 128u)
{
	return !value.empty() && value.size() <= maximum &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char character)
			   {
				   return 0 != std::isalnum(character) || character == '_' || character == '-' || character == '.';
			   });
}

// 대표 호출 위치 · CWorldGameplayDocument::Is_Valid (value에 placement.npcIdleClip 전달)
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool_t Is_ValidClipName(const string& value)
{
	return !value.empty() && value.size() <= 64u &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char character)
			   {
				   return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
						  (character >= '0' && character <= '9') || character == '_' || character == '~' ||
						  character == '.' || character == '-';
			   });
}

// 호출 위치 · Read_NpcBehavior
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다.
static bool_t Read_Uint32(const DATA_JSON_VALUE* value, uint32_t& outValue, const uint32_t maximum = UINT32_MAX)
{
	if (!Is_IntegerNumber(value) || value->Get_Number() < 0.0 || value->Get_Number() > maximum)
	{
		return false;
	}

	outValue = static_cast<uint32_t>(value->Get_Number());

	return true;
}

// 호출 위치 · Read_NpcBehavior (outValue에 behavior.moveSpeed 전달)
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_FiniteFloat(const DATA_JSON_VALUE* value, f32_t& outValue)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
	{
		return false;
	}

	outValue = static_cast<f32_t>(value->Get_Number());

	return std::isfinite(outValue);
}

// 호출 위치 · CWorldGameplayDocument::Load (outBehavior에 record.npcBehavior 전달)
// behavior의 값을 출력 참조 outBehavior로 옮긴다.
static bool_t Read_NpcBehavior(const DATA_JSON_VALUE* value, optional<WORLD_NPC_BEHAVIOR>& outBehavior)
{
	// 판단 1. value의 멤버 Is_Null에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == value)
	{
		return false;
	}

	if (value->Is_Null())
	{
		outBehavior.reset();
		return true;
	}

	if (!Is_ExactObject(
			*value,
			{"mode",
			 "routeMode",
			 "actionSelection",
			 "walkClip",
			 "moveSpeed",
			 "wanderRadius",
			 "randomSeed",
			 "startDelayMs",
			 "idleMinMs",
			 "idleMaxMs",
			 "lookTargetPlacementId",
			 "waypoints",
			 "actions"}))
	{
		return false;
	}

	WORLD_NPC_BEHAVIOR behavior;
	const DATA_JSON_VALUE* mode = value->Find("mode");
	const DATA_JSON_VALUE* routeMode = value->Find("routeMode");
	const DATA_JSON_VALUE* actionSelection = value->Find("actionSelection");
	const DATA_JSON_VALUE* walkClip = value->Find("walkClip");
	const DATA_JSON_VALUE* lookTarget = value->Find("lookTargetPlacementId");
	const DATA_JSON_VALUE* waypoints = value->Find("waypoints");
	const DATA_JSON_VALUE* actions = value->Find("actions");

	// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	// 실패 조건 1. NPC 행동 모드와 이동 값은 필요한 JSON 타입·허용 범위를 갖춰야 한다.
	// 실패 조건 2. 대기 시간 등 선택 동작 설정도 함께 읽어야 행동 단위가 완성된다.
	if (nullptr == mode || !mode->Is_String() ||
		!CWorldGameplayDocument::Try_ParseNpcBehaviorMode(mode->Get_String(), behavior.eMode) || nullptr == routeMode ||
		!routeMode->Is_String() ||
		!CWorldGameplayDocument::Try_ParseNpcRouteMode(routeMode->Get_String(), behavior.eRouteMode) ||
		nullptr == actionSelection || !actionSelection->Is_String() ||
		!CWorldGameplayDocument::Try_ParseNpcActionSelection(
			actionSelection->Get_String(),
			behavior.eActionSelection) ||
		nullptr == walkClip || (!walkClip->Is_Null() && !walkClip->Is_String()) || nullptr == lookTarget ||
		(!lookTarget->Is_Null() && !lookTarget->Is_String()) || nullptr == waypoints || !waypoints->Is_Array() ||
		waypoints->Get_Array().size() > MAX_NPC_WAYPOINT_COUNT || nullptr == actions || !actions->Is_Array() ||
		actions->Get_Array().size() > MAX_NPC_ACTION_COUNT ||
		!Read_FiniteFloat(value->Find("moveSpeed"), behavior.moveSpeed) ||
		!Read_FiniteFloat(value->Find("wanderRadius"), behavior.wanderRadius) ||
		!Read_Uint32(value->Find("randomSeed"), behavior.randomSeed) ||
		!Read_Uint32(value->Find("startDelayMs"), behavior.startDelayMs, MAX_NPC_TIME_MS) ||
		!Read_Uint32(value->Find("idleMinMs"), behavior.idleMinMs, MAX_NPC_TIME_MS) ||
		!Read_Uint32(value->Find("idleMaxMs"), behavior.idleMaxMs, MAX_NPC_TIME_MS))
	{
		return false;
	}

	behavior.walkClip = walkClip->Is_String() ? walkClip->Get_String() : string{};
	behavior.lookTargetPlacementId = lookTarget->Is_String() ? lookTarget->Get_String() : string{};

	// 판단 3. behavior.waypoints에 넣을 값은 waypoints->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& waypointValue : waypoints->Get_Array())
	{
		if (!Is_ExactObject(waypointValue, {"waypointId", "position", "waitMs", "lookYawDegrees"}))
		{
			return false;
		}

		WORLD_NPC_WAYPOINT waypoint;
		const DATA_JSON_VALUE* waypointId = waypointValue.Find("waypointId");
		const DATA_JSON_VALUE* lookYaw = waypointValue.Find("lookYawDegrees");

		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 waypointId의 JSON 형식을 먼저 확인한다.
		if (nullptr == waypointId || !waypointId->Is_String() ||
			!Read_Position(waypointValue.Find("position"), waypoint.position) ||
			!Read_Uint32(waypointValue.Find("waitMs"), waypoint.waitMs, MAX_NPC_TIME_MS) || nullptr == lookYaw ||
			(!lookYaw->Is_Null() && !lookYaw->Is_Number()))
		{
			return false;
		}

		waypoint.waypointId = waypointId->Get_String();

		if (lookYaw->Is_Number())
		{
			f32_t parsedYaw = 0.f;

			if (!Read_FiniteFloat(lookYaw, parsedYaw))
			{
				return false;
			}

			waypoint.lookYawDegrees = parsedYaw;
		}

		behavior.waypoints.push_back(std::move(waypoint));
	}

	for (const DATA_JSON_VALUE& actionValue : actions->Get_Array())
	{
		if (!Is_ExactObject(
				actionValue,
				{"actionId",
				 "clipName",
				 "loop",
				 "durationMs",
				 "waitAfterMs",
				 "weight",
				 "playbackRate",
				 "blendSeconds"}))
		{
			return false;
		}

		WORLD_NPC_ACTION action;
		const DATA_JSON_VALUE* actionId = actionValue.Find("actionId");
		const DATA_JSON_VALUE* clipName = actionValue.Find("clipName");
		const DATA_JSON_VALUE* loop = actionValue.Find("loop");

		// 판단 4. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 actionId의 JSON 형식을 먼저 확인한다.
		// 실패 조건 1. NPC 행동 행의 액션 ID와 종류를 먼저 확인한다.
		// 실패 조건 2. 재생·대기·혼합 수치까지 유한해야 시간에 따른 동작을 준비할 수 있다.
		if (nullptr == actionId || !actionId->Is_String() || nullptr == clipName || !clipName->Is_String() ||
			nullptr == loop || !loop->Is_Boolean() ||
			!Read_Uint32(actionValue.Find("durationMs"), action.durationMs, MAX_NPC_TIME_MS) ||
			!Read_Uint32(actionValue.Find("waitAfterMs"), action.waitAfterMs, MAX_NPC_TIME_MS) ||
			!Read_Uint32(actionValue.Find("weight"), action.weight, 100000u) ||
			!Read_FiniteFloat(actionValue.Find("playbackRate"), action.playbackRate) ||
			!Read_FiniteFloat(actionValue.Find("blendSeconds"), action.blendSeconds))
		{
			return false;
		}

		action.actionId = actionId->Get_String();
		action.clipName = clipName->Get_String();
		action.loop = loop->Get_Boolean();
		behavior.actions.push_back(std::move(action));
	}

	if (!CWorldGameplayDocument::Is_ValidNpcBehavior(behavior))
	{
		return false;
	}

	outBehavior = std::move(behavior);

	return true;
}

// 호출 위치 · CWorldGameplayDocument::Save
// temporary에 준비한 파일을 destination 경로로 교체한다.
static bool_t CommitTemporaryFile(const std::filesystem::path& destination, const std::filesystem::path& temporary)
{
	error_code existsError;

	if (std::filesystem::exists(destination, existsError) &&
		ReplaceFileW(destination.c_str(), temporary.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr))
	{
		return true;
	}

	return MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

NS_BEGIN(Client)
// 직접 호출 · SequencerPreview::Begin_KoukuWorldPreview(SequencerPreviewWorld.cpp)
// path 경로를 바이너리 스트림 input으로 열어 읽는다. root에서 "schema"에 대응하는 항목을 찾는다.
bool_t CWorldGameplayDocument::Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus)
{
	error_code existsError;

	if (!std::filesystem::exists(path, existsError))
	{
		m_Placements.clear();
		m_iRevision = 1;
		outStatus = "No gameplay document; starting empty";
		return !existsError;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = "Could not open gameplay document: " + path.string();
		return false;
	}

	const string text((std::istreambuf_iterator<char_t>(input)), std::istreambuf_iterator<char_t>());

	DATA_JSON_VALUE root;
	string parseError;

	if (!CDataJson::Parse(text, root, parseError) ||
		!Is_ExactObject(root, {"schema", "formatVersion", "areaId", "revision", "placements"}))
	{
		outStatus = "Gameplay JSON root is invalid: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = root.Find("schema");
	const DATA_JSON_VALUE* version = root.Find("formatVersion");
	const DATA_JSON_VALUE* areaId = root.Find("areaId");
	const DATA_JSON_VALUE* revision = root.Find("revision");
	const DATA_JSON_VALUE* placements = root.Find("placements");

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	// 실패 조건 1. 게임플레이 문서의 스키마·버전과 소유 영역이 현재 맵과 같아야 한다.
	// 실패 조건 2. 배치 목록의 타입과 개수 상한을 확인한 뒤에만 각 배치를 읽는다.
	if (nullptr == schema || !schema->Is_String() || schema->Get_String() != SCHEMA || !Is_IntegerNumber(version) ||
		version->Get_Number() != FORMAT_VERSION || nullptr == areaId || !areaId->Is_String() ||
		areaId->Get_String() != expectedAreaId || !Is_IntegerNumber(revision) || revision->Get_Number() < 1.0 ||
		revision->Get_Number() > UINT32_MAX || nullptr == placements || !placements->Is_Array() ||
		placements->Get_Array().size() > MAX_PLACEMENT_COUNT)
	{
		outStatus = "Gameplay JSON header is invalid or belongs to another area";
		return false;
	}

	vector<WORLD_GAMEPLAY_PLACEMENT> staged;
	unordered_set<string> ids;
	staged.reserve(placements->Get_Array().size());

	// 판단 2. placements->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : placements->Get_Array())
	{
		const DATA_JSON_VALUE* placementId = value.Find("placementId");
		const DATA_JSON_VALUE* kind = value.Find("kind");
		WORLD_GAMEPLAY_PLACEMENT record;

		// 판단 2-1. placementId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == placementId || !placementId->Is_String() || nullptr == kind || !kind->Is_String() ||
			!Try_ParseKind(kind->Get_String(), record.eKind))
		{
			outStatus = "Gameplay placement identity or kind is invalid";
			return false;
		}

		const bool_t actorPlacement = WORLD_PLACEMENT_KIND::PLAYER_SPAWN == record.eKind ||
									  WORLD_PLACEMENT_KIND::NPC == record.eKind ||
									  WORLD_PLACEMENT_KIND::BOSS == record.eKind;
		const bool_t triggerPlacement = WORLD_PLACEMENT_KIND::TRIGGER_BOX == record.eKind;
		const bool_t collisionPlacement = WORLD_PLACEMENT_KIND::COLLISION_BOX == record.eKind;
		const bool_t destroyablePlacement = WORLD_PLACEMENT_KIND::DESTROYABLE == record.eKind;
		const bool_t npcPlacement = WORLD_PLACEMENT_KIND::NPC == record.eKind;

		// 실패 조건 1. NPC·트리거·충돌체 등 배치 종류마다 필요한 필드 집합이 다르다.
		// 실패 조건 2. 현재 종류에 맞는 필수 필드가 빠지거나 다른 종류의 필드가 섞이면 이 행을 거절한다.
		if ((npcPlacement && !Is_ExactObject(
								 value,
								 {"placementId",
								  "kind",
								  "archetypeId",
								  "encounterId",
								  "position",
								  "yawDegrees",
								  "enabled",
								  "idleClip",
								  "behavior"})) ||
			(actorPlacement && !npcPlacement &&
			 !Is_ExactObject(
				 value,
				 {"placementId", "kind", "archetypeId", "encounterId", "position", "yawDegrees", "enabled"})) ||
			(triggerPlacement &&
			 !Is_ExactObjectWithOptional(
				 value,
				 {"placementId", "kind", "position", "yawDegrees", "enabled", "halfExtents", "triggerOnce", "events"},
				 {"requiresInteract", "interactAction"})) ||
			(collisionPlacement &&
			 !Is_ExactObject(value, {"placementId", "kind", "position", "yawDegrees", "enabled", "halfExtents"})) ||
			(destroyablePlacement && !Is_ExactObject(
										 value,
										 {"placementId",
										  "kind",
										  "position",
										  "yawDegrees",
										  "enabled",
										  "deployRuntimePlacementId",
										  "initialState"})))
		{
			outStatus = "Gameplay placement has missing or unknown kind fields";
			return false;
		}

		const DATA_JSON_VALUE* yaw = value.Find("yawDegrees");
		const DATA_JSON_VALUE* enabled = value.Find("enabled");

		// 판단 2-2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 yaw의 JSON 형식을 먼저 확인한다.
		if (nullptr == yaw || !yaw->Is_Number() || nullptr == enabled || !enabled->Is_Boolean() ||
			!Read_Position(value.Find("position"), record.position))
		{
			outStatus = "Gameplay placement field type is invalid";
			return false;
		}

		record.placementId = placementId->Get_String();
		record.yawDegrees = static_cast<f32_t>(yaw->Get_Number());
		record.isEnabled = enabled->Get_Boolean();

		if (actorPlacement)
		{
			const DATA_JSON_VALUE* archetypeId = value.Find("archetypeId");
			const DATA_JSON_VALUE* encounterId = value.Find("encounterId");

			if (nullptr == archetypeId || (!archetypeId->Is_Null() && !archetypeId->Is_String()) ||
				nullptr == encounterId || (!encounterId->Is_Null() && !encounterId->Is_String()))
			{
				outStatus = "Gameplay actor reference has an invalid type";
				return false;
			}

			record.archetypeId = archetypeId->Is_String() ? archetypeId->Get_String() : string{};
			record.encounterId = encounterId->Is_String() ? encounterId->Get_String() : string{};

			if (npcPlacement)
			{
				const DATA_JSON_VALUE* idleClip = value.Find("idleClip");

				if (nullptr == idleClip || (!idleClip->Is_Null() && !idleClip->Is_String()) ||
					(idleClip->Is_String() && !Is_ValidClipName(idleClip->Get_String())))
				{
					outStatus = "Gameplay npc idleClip is invalid";
					return false;
				}

				record.npcIdleClip = idleClip->Is_String() ? idleClip->Get_String() : string{};

				if (!Read_NpcBehavior(value.Find("behavior"), record.npcBehavior))
				{
					outStatus = "Gameplay npc behavior is invalid";
					return false;
				}
			}
		}
		else if (triggerPlacement)
		{
			const DATA_JSON_VALUE* triggerOnce = value.Find("triggerOnce");
			const DATA_JSON_VALUE* events = value.Find("events");

			if (!Read_PositiveExtents(value.Find("halfExtents"), record.halfExtents) || nullptr == triggerOnce ||
				!triggerOnce->Is_Boolean() || nullptr == events || !events->Is_Array() ||
				(record.isEnabled && events->Get_Array().empty()) || events->Get_Array().size() > 32u)
			{
				outStatus = "Gameplay trigger shape or event list is invalid";
				return false;
			}

			record.isTriggerOnce = triggerOnce->Get_Boolean();

			const DATA_JSON_VALUE* requiresInteract = value.Find("requiresInteract");

			// 판단 2-3. requiresInteract의 참조를 얻은 경우에만 멤버 Is_Boolean에 접근한다.
			if (nullptr != requiresInteract)
			{
				// 판단 2-3-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 requiresInteract의 JSON 형식을 먼저 확인한다.
				if (!requiresInteract->Is_Boolean())
				{
					outStatus = "Gameplay trigger requiresInteract is invalid";
					return false;
				}

				record.requiresInteract = requiresInteract->Get_Boolean();
			}

			const DATA_JSON_VALUE* interactAction = value.Find("interactAction");

			if (nullptr != interactAction)
			{
				if (!interactAction->Is_String() || interactAction->Get_String().empty())
				{
					outStatus = "Gameplay trigger interactAction is invalid";
					return false;
				}

				record.strInteractAction = interactAction->Get_String();
			}

			// 판단 2-4. events->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const DATA_JSON_VALUE& eventValue : events->Get_Array())
			{
				const DATA_JSON_VALUE* eventType = eventValue.Find("type");
				WORLD_TRIGGER_EVENT event;

				// 판단 2-4-1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
				if (nullptr == eventType || !eventType->Is_String() ||
					!Try_ParseTriggerEventKind(eventType->Get_String(), event.eKind))
				{
					outStatus = "Gameplay trigger event identity is invalid";
					return false;
				}

				if (WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER == event.eKind)
				{
					const auto* koukuMode = eventValue.Find("koukuHudMode");
					const auto* trackMove = eventValue.Find("trackMove");

					// 판단 2-4-2. trackMove의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (nullptr != koukuMode && nullptr != trackMove ||
						!(nullptr == trackMove
							  ? (nullptr == koukuMode
									 ? Is_ExactObject(
										   eventValue,
										   {"type", "targetPosition", "durationSeconds", "arcHeight"})
									 : Is_ExactObject(
										   eventValue,
										   {"type", "targetPosition", "durationSeconds", "arcHeight", "koukuHudMode"}))
							  : Is_ExactObject(
									eventValue,
									{"type", "targetPosition", "durationSeconds", "arcHeight", "trackMove"})) ||
						!Read_Position(eventValue.Find("targetPosition"), event.targetPosition))
					{
						outStatus = "Gameplay movePlayer event has invalid fields";
						return false;
					}

					const DATA_JSON_VALUE* duration = eventValue.Find("durationSeconds");
					const DATA_JSON_VALUE* arcHeight = eventValue.Find("arcHeight");

					// 판단 2-4-3. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 duration의 JSON 형식을 먼저 확인한다.
					if (nullptr == duration || !duration->Is_Number() || nullptr == arcHeight ||
						!arcHeight->Is_Number())
					{
						outStatus = "Gameplay movePlayer timing is invalid";
						return false;
					}

					event.durationSeconds = static_cast<f32_t>(duration->Get_Number());
					event.arcHeight = static_cast<f32_t>(arcHeight->Get_Number());

					// 판단 2-4-4. koukuMode의 참조를 얻은 경우에만 멤버 Is_String에 접근한다.
					if (nullptr != koukuMode)
					{
						// 판단 2-4-4-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 koukuMode의 JSON 형식을 먼저 확인한다.
						if (!koukuMode->Is_String() ||
							(koukuMode->Get_String() != "MARIO" && koukuMode->Get_String() != "MAZE" &&
							 koukuMode->Get_String() != "NONE"))
						{
							outStatus = "Gameplay movePlayer Kouku HUD mode is invalid";
							return false;
						}

						event.koukuHudMode = koukuMode->Get_String();
					}

					if (nullptr != trackMove)
					{
						if (!Is_ExactObject(*trackMove, {"style", "facingYawDegrees", "samples"}))
						{
							outStatus = "Gameplay movePlayer trackMove fields are invalid";
							return false;
						}

						const auto* style = trackMove->Find("style");
						const auto* facing = trackMove->Find("facingYawDegrees");
						const auto* samples = trackMove->Find("samples");

						if (nullptr == style || !style->Is_String() || style->Get_String() != "wallClimb" ||
							nullptr == facing || !facing->Is_Number() || nullptr == samples || !samples->Is_Array() ||
							samples->Get_Array().size() < 2u || samples->Get_Array().size() > 181u)
						{
							outStatus = "Gameplay movePlayer wallClimb track is invalid";
							return false;
						}

						event.trackMoveStyle = style->Get_String();
						event.trackMoveFacingYawDegrees = static_cast<f32_t>(facing->Get_Number());
						uint32_t previousTimeMs = 0u;

						// 판단 2-4-5. event.trackMoveSamples에 넣을 값은 samples->Get_Array()의 각 항목에서 가져온다.
						for (const DATA_JSON_VALUE& sampleValue : samples->Get_Array())
						{
							if (!Is_ExactObject(sampleValue, {"timeMs", "position"}))
							{
								return false;
							}

							const auto* timeMs = sampleValue.Find("timeMs");
							WORLD_TRIGGER_EVENT::TRACK_MOVE_SAMPLE sample{};

							// 판단 2-4-5-1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 timeMs의 JSON 형식을 먼저 확인한다.
							if (nullptr == timeMs || !timeMs->Is_Number() ||
								!Read_Position(sampleValue.Find("position"), sample.position))
							{
								return false;
							}

							const double rawTimeMs = timeMs->Get_Number();

							// 판단 2-4-5-2. rawTimeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
							if (!std::isfinite(rawTimeMs) || rawTimeMs < 0.0 || rawTimeMs > 10000.0 ||
								std::floor(rawTimeMs) != rawTimeMs ||
								(!event.trackMoveSamples.empty() && static_cast<uint32_t>(rawTimeMs) <= previousTimeMs))
							{
								return false;
							}

							sample.timeMs = static_cast<uint32_t>(rawTimeMs);
							previousTimeMs = sample.timeMs;
							event.trackMoveSamples.push_back(sample);
						}

						// 판단 2-4-6. event.trackMoveFacingYawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
						if (!std::isfinite(event.trackMoveFacingYawDegrees) ||
							std::abs(event.trackMoveFacingYawDegrees) > 360.f ||
							event.trackMoveSamples.front().timeMs != 0u ||
							std::abs(
								event.durationSeconds -
								static_cast<f32_t>(event.trackMoveSamples.back().timeMs) / 1000.f) > .001f)
						{
							return false;
						}

						const float3_t& lastPosition = event.trackMoveSamples.back().position;

						if (std::abs(event.targetPosition.x - lastPosition.x) > .001f ||
							std::abs(event.targetPosition.y - lastPosition.y) > .001f ||
							std::abs(event.targetPosition.z - lastPosition.z) > .001f)
						{
							return false;
						}
					}
				}
				else if (WORLD_TRIGGER_EVENT_KIND::CHANGE_LEVEL == event.eKind)
				{
					/* The optional landing placement names where the player stands in the
					   target world (the ship dock and its return use it). */
					const DATA_JSON_VALUE* landing = eventValue.Find("spawnPlacementId");

					if (nullptr != landing ? !Is_ExactObject(eventValue, {"type", "targetWorldId", "spawnPlacementId"})
										   : !Is_ExactObject(eventValue, {"type", "targetWorldId"}))
					{
						outStatus = "Gameplay changeLevel event has invalid fields";
						return false;
					}

					if (nullptr != landing)
					{
						if (!landing->Is_String() || !Is_ValidStableId(landing->Get_String()))
						{
							outStatus = "Gameplay changeLevel landing placement is invalid";
							return false;
						}

						event.targetId = landing->Get_String();
					}

					const DATA_JSON_VALUE* targetWorldId = eventValue.Find("targetWorldId");

					if (nullptr == targetWorldId || !targetWorldId->Is_String() ||
						!Try_ParseWorldId(targetWorldId->Get_String(), event.eTargetWorldId))
					{
						outStatus = "Gameplay changeLevel target world is invalid";
						return false;
					}
				}
				else if (WORLD_TRIGGER_EVENT_KIND::ACTIVATE_SPAWN_GROUP == event.eKind)
				{
					if (!Is_ExactObject(eventValue, {"type", "spawnGroupId"}))
					{
						outStatus = "Gameplay activateSpawnGroup event has invalid fields";
						return false;
					}

					const DATA_JSON_VALUE* spawnGroupId = eventValue.Find("spawnGroupId");

					if (nullptr == spawnGroupId || !spawnGroupId->Is_String())
					{
						return false;
					}

					event.targetId = spawnGroupId->Get_String();
				}
				else if (WORLD_TRIGGER_EVENT_KIND::ACTIVATE_ENCOUNTER == event.eKind)
				{
					if (!Is_ExactObject(eventValue, {"type", "targetPlacementId"}))
					{
						outStatus = "Gameplay activateEncounter event has invalid fields";
						return false;
					}

					const DATA_JSON_VALUE* targetPlacementId = eventValue.Find("targetPlacementId");

					if (nullptr == targetPlacementId || !targetPlacementId->Is_String())
					{
						return false;
					}

					event.targetId = targetPlacementId->Get_String();
				}
				else if (WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE == event.eKind)
				{
					if (!Is_ExactObject(eventValue, {"type", "sequenceInstanceId"}))
					{
						outStatus = "Gameplay playSequence event has invalid fields";
						return false;
					}

					const DATA_JSON_VALUE* sequenceInstanceId = eventValue.Find("sequenceInstanceId");

					if (nullptr == sequenceInstanceId || !sequenceInstanceId->Is_String() ||
						!Is_ValidStableId(sequenceInstanceId->Get_String()))
					{
						outStatus = "Gameplay playSequence target is invalid";
						return false;
					}

					event.targetId = sequenceInstanceId->Get_String();
				}
				else if (WORLD_TRIGGER_EVENT_KIND::CLAIM_CARD_MAZE_TELESCOPE == event.eKind)
				{
					if (!Is_ExactObject(eventValue, {"type", "targetId"}))
					{
						outStatus = "Gameplay claimCardMazeTelescope event has invalid fields";
						return false;
					}

					const DATA_JSON_VALUE* targetId = eventValue.Find("targetId");

					if (nullptr == targetId || !targetId->Is_String() || !Is_ValidStableId(targetId->Get_String()))
					{
						outStatus = "Gameplay claimCardMazeTelescope target is invalid";
						return false;
					}

					event.targetId = targetId->Get_String();
				}
				else
				{
					if (!Is_ExactObject(eventValue, {"type", "targetId", "value"}))
					{
						outStatus = "Gameplay trigger event has unknown fields";
						return false;
					}

					const DATA_JSON_VALUE* targetId = eventValue.Find("targetId");
					const DATA_JSON_VALUE* eventValueField = eventValue.Find("value");

					if (nullptr == targetId || !targetId->Is_String())
					{
						return false;
					}

					event.targetId = targetId->Get_String();

					if (WORLD_TRIGGER_EVENT_KIND::SET_CONDITION == event.eKind)
					{
						if (nullptr == eventValueField || !eventValueField->Is_Boolean())
						{
							return false;
						}

						event.conditionValue = eventValueField->Get_Boolean();
					}
					else if (
						nullptr == eventValueField || !eventValueField->Is_String() ||
						!Try_ParseDestroyableState(eventValueField->Get_String(), event.eDestroyableState))
					{
						return false;
					}
				}

				record.triggerEvents.push_back(std::move(event));
			}
		}
		else if (collisionPlacement)
		{
			if (!Read_PositiveExtents(value.Find("halfExtents"), record.halfExtents))
			{
				outStatus = "Gameplay collision shape is invalid";
				return false;
			}
		}
		else
		{
			const DATA_JSON_VALUE* deployId = value.Find("deployRuntimePlacementId");
			const DATA_JSON_VALUE* initialState = value.Find("initialState");

			if (nullptr == deployId || !deployId->Is_String() || nullptr == initialState ||
				!initialState->Is_String() ||
				!Try_ParseDestroyableState(initialState->Get_String(), record.eInitialState))
			{
				outStatus = "Gameplay destroyable binding is invalid";
				return false;
			}

			const string& deployText = deployId->Get_String();
			const auto parsed = std::from_chars(
				deployText.data(),
				deployText.data() + deployText.size(),
				record.deployRuntimePlacementId);

			if (std::errc{} != parsed.ec || parsed.ptr != deployText.data() + deployText.size() ||
				0u == record.deployRuntimePlacementId)
			{
				outStatus = "Gameplay destroyable runtime placement ID is invalid";
				return false;
			}
		}

		// 판단 2-5. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_Valid(record) || !ids.insert(record.placementId).second)
		{
			outStatus = "Gameplay placement ID is duplicate or invalid: " + record.placementId;
			return false;
		}

		staged.push_back(std::move(record));
	}

	for (const WORLD_GAMEPLAY_PLACEMENT& placement : staged)
	{
		if (WORLD_PLACEMENT_KIND::NPC == placement.eKind && placement.npcBehavior.has_value() &&
			!placement.npcBehavior->lookTargetPlacementId.empty())
		{
			const auto target = std::find_if(
				staged.begin(),
				staged.end(),
				[&](const WORLD_GAMEPLAY_PLACEMENT& value)
				{
					return value.placementId == placement.npcBehavior->lookTargetPlacementId;
				});

			if (staged.end() == target || WORLD_PLACEMENT_KIND::NPC != target->eKind || !target->isEnabled ||
				target->placementId == placement.placementId)
			{
				outStatus = "NPC behavior references an unknown NPC: " + placement.npcBehavior->lookTargetPlacementId;
				return false;
			}
		}

		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement.eKind)
		{
			continue;
		}

		for (const WORLD_TRIGGER_EVENT& event : placement.triggerEvents)
		{
			if (WORLD_TRIGGER_EVENT_KIND::SET_DESTROYABLE_STATE == event.eKind)
			{
				const auto target = std::find_if(
					staged.begin(),
					staged.end(),
					[&](const WORLD_GAMEPLAY_PLACEMENT& value)
					{
						return value.placementId == event.targetId;
					});

				if (staged.end() == target || WORLD_PLACEMENT_KIND::DESTROYABLE != target->eKind)
				{
					outStatus = "Trigger references an unknown destroyable: " + event.targetId;
					return false;
				}
			}
		}
	}

	m_Placements = std::move(staged);
	m_iRevision = static_cast<uint32_t>(revision->Get_Number());
	outStatus = "Loaded gameplay placements: " + std::to_string(m_Placements.size());

	return true;
}

// areaId가 비어 있는 경우 또는 m_Placements.size() 값이 MAX_PLACEMENT_COUNT 초과인 경우 false를 반환한다.
bool_t CWorldGameplayDocument::Save(const std::filesystem::path& path, const string& areaId, string& outStatus) const
{
	if (areaId.empty() || m_Placements.size() > MAX_PLACEMENT_COUNT)
	{
		outStatus = "Gameplay save header is invalid";
		return false;
	}

	vector<WORLD_GAMEPLAY_PLACEMENT> sorted = m_Placements;
	std::sort(
		sorted.begin(),
		sorted.end(),
		[](const auto& left, const auto& right)
		{
			return left.placementId < right.placementId;
		});

	for (size_t index = 0; index < sorted.size(); ++index)
	{
		if (!Is_Valid(sorted[index]) || (0u != index && sorted[index - 1u].placementId == sorted[index].placementId))
		{
			outStatus = "Gameplay save rejected invalid or duplicate placement";
			return false;
		}
	}

	unordered_set<uint64_t> deployRuntimeIds;

	for (const WORLD_GAMEPLAY_PLACEMENT& placement : sorted)
	{
		// 판단 1. deployRuntimeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (WORLD_PLACEMENT_KIND::DESTROYABLE == placement.eKind &&
			!deployRuntimeIds.insert(placement.deployRuntimePlacementId).second)
		{
			outStatus = "Gameplay save rejected duplicate deploy runtime binding";
			return false;
		}

		if (WORLD_PLACEMENT_KIND::NPC == placement.eKind && placement.npcBehavior.has_value() &&
			!placement.npcBehavior->lookTargetPlacementId.empty())
		{
			const auto target = std::find_if(
				sorted.begin(),
				sorted.end(),
				[&](const WORLD_GAMEPLAY_PLACEMENT& value)
				{
					return value.placementId == placement.npcBehavior->lookTargetPlacementId;
				});

			if (sorted.end() == target || WORLD_PLACEMENT_KIND::NPC != target->eKind || !target->isEnabled ||
				target->placementId == placement.placementId)
			{
				outStatus = "NPC behavior target is not another NPC: " + placement.npcBehavior->lookTargetPlacementId;
				return false;
			}
		}

		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement.eKind)
		{
			continue;
		}

		if (placement.isEnabled && placement.triggerEvents.empty())
		{
			outStatus = "Enabled gameplay trigger requires at least one event";
			return false;
		}

		for (const WORLD_TRIGGER_EVENT& event : placement.triggerEvents)
		{
			if (WORLD_TRIGGER_EVENT_KIND::SET_DESTROYABLE_STATE != event.eKind)
			{
				continue;
			}

			const auto target = std::find_if(
				sorted.begin(),
				sorted.end(),
				[&](const WORLD_GAMEPLAY_PLACEMENT& value)
				{
					return value.placementId == event.targetId;
				});

			if (sorted.end() == target || WORLD_PLACEMENT_KIND::DESTROYABLE != target->eKind)
			{
				outStatus = "Gameplay trigger target is not a destroyable: " + event.targetId;
				return false;
			}
		}
	}

	error_code directoryError;
	std::filesystem::create_directories(path.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create gameplay authoring directory";
		return false;
	}

	const std::filesystem::path temporary = path.wstring() + L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create gameplay temporary file";
		return false;
	}

	output << "{\n"
		   << "  \"schema\": \"" << SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << FORMAT_VERSION << ",\n"
		   << "  \"areaId\": \"" << CDataJson::Escape(areaId) << "\",\n"
		   << "  \"revision\": " << m_iRevision << ",\n"
		   << "  \"placements\": [";
	output << std::setprecision(9);

	for (size_t index = 0; index < sorted.size(); ++index)
	{
		const WORLD_GAMEPLAY_PLACEMENT& record = sorted[index];
		output << (0u == index ? "\n" : ",\n") << "    {\n"
			   << "      \"placementId\": \"" << CDataJson::Escape(record.placementId) << "\",\n"
			   << "      \"kind\": \"" << Kind_ToString(record.eKind) << "\",\n";

		const bool_t actorPlacement = WORLD_PLACEMENT_KIND::PLAYER_SPAWN == record.eKind ||
									  WORLD_PLACEMENT_KIND::NPC == record.eKind ||
									  WORLD_PLACEMENT_KIND::BOSS == record.eKind;

		if (actorPlacement)
		{
			output << "      \"archetypeId\": ";

			if (record.archetypeId.empty())
			{
				output << "null";
			}
			else
			{
				output << '"' << CDataJson::Escape(record.archetypeId) << '"';
			}

			output << ",\n      \"encounterId\": ";

			if (record.encounterId.empty())
			{
				output << "null";
			}
			else
			{
				output << '"' << CDataJson::Escape(record.encounterId) << '"';
			}

			if (WORLD_PLACEMENT_KIND::NPC == record.eKind)
			{
				output << ",\n      \"idleClip\": ";

				if (record.npcIdleClip.empty())
				{
					output << "null";
				}
				else
				{
					output << '"' << CDataJson::Escape(record.npcIdleClip) << '"';
				}

				output << ",\n      \"behavior\": ";

				if (!record.npcBehavior.has_value())
				{
					output << "null";
				}
				else
				{
					const WORLD_NPC_BEHAVIOR& behavior = *record.npcBehavior;
					output << "{\n"
						   << "        \"mode\": \"" << NpcBehaviorMode_ToString(behavior.eMode) << "\",\n"
						   << "        \"routeMode\": \"" << NpcRouteMode_ToString(behavior.eRouteMode) << "\",\n"
						   << "        \"actionSelection\": \""
						   << NpcActionSelection_ToString(behavior.eActionSelection) << "\",\n"
						   << "        \"walkClip\": ";

					if (behavior.walkClip.empty())
					{
						output << "null";
					}
					else
					{
						output << '"' << CDataJson::Escape(behavior.walkClip) << '"';
					}

					output << ",\n"
						   << "        \"moveSpeed\": " << behavior.moveSpeed << ",\n"
						   << "        \"wanderRadius\": " << behavior.wanderRadius << ",\n"
						   << "        \"randomSeed\": " << behavior.randomSeed << ",\n"
						   << "        \"startDelayMs\": " << behavior.startDelayMs << ",\n"
						   << "        \"idleMinMs\": " << behavior.idleMinMs << ",\n"
						   << "        \"idleMaxMs\": " << behavior.idleMaxMs << ",\n"
						   << "        \"lookTargetPlacementId\": ";

					if (behavior.lookTargetPlacementId.empty())
					{
						output << "null";
					}
					else
					{
						output << '"' << CDataJson::Escape(behavior.lookTargetPlacementId) << '"';
					}

					output << ",\n        \"waypoints\": [";

					for (size_t waypointIndex = 0; waypointIndex < behavior.waypoints.size(); ++waypointIndex)
					{
						const WORLD_NPC_WAYPOINT& waypoint = behavior.waypoints[waypointIndex];
						output << (0u == waypointIndex ? "\n" : ",\n") << "          { \"waypointId\": \""
							   << CDataJson::Escape(waypoint.waypointId) << "\", "
							   << "\"position\": [" << waypoint.position.x << ", " << waypoint.position.y << ", "
							   << waypoint.position.z << "], "
							   << "\"waitMs\": " << waypoint.waitMs << ", "
							   << "\"lookYawDegrees\": ";

						if (waypoint.lookYawDegrees.has_value())
						{
							output << *waypoint.lookYawDegrees;
						}
						else
						{
							output << "null";
						}

						output << " }";
					}

					output << (behavior.waypoints.empty() ? "],\n" : "\n        ],\n") << "        \"actions\": [";

					for (size_t actionIndex = 0; actionIndex < behavior.actions.size(); ++actionIndex)
					{
						const WORLD_NPC_ACTION& action = behavior.actions[actionIndex];
						output << (0u == actionIndex ? "\n" : ",\n") << "          { \"actionId\": \""
							   << CDataJson::Escape(action.actionId) << "\", "
							   << "\"clipName\": \"" << CDataJson::Escape(action.clipName) << "\", "
							   << "\"loop\": " << (action.loop ? "true" : "false") << ", "
							   << "\"durationMs\": " << action.durationMs << ", "
							   << "\"waitAfterMs\": " << action.waitAfterMs << ", "
							   << "\"weight\": " << action.weight << ", "
							   << "\"playbackRate\": " << action.playbackRate << ", "
							   << "\"blendSeconds\": " << action.blendSeconds << " }";
					}

					output << (behavior.actions.empty() ? "]\n" : "\n        ]\n") << "      }";
				}
			}

			output << ",\n";
		}

		output << "      \"position\": [" << record.position.x << ", " << record.position.y << ", " << record.position.z
			   << "],\n"
			   << "      \"yawDegrees\": " << record.yawDegrees << ",\n"
			   << "      \"enabled\": " << (record.isEnabled ? "true" : "false");

		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX == record.eKind || WORLD_PLACEMENT_KIND::COLLISION_BOX == record.eKind)
		{
			output << ",\n      \"halfExtents\": [" << record.halfExtents.x << ", " << record.halfExtents.y << ", "
				   << record.halfExtents.z << "]";
		}

		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX == record.eKind)
		{
			output << ",\n      \"triggerOnce\": " << (record.isTriggerOnce ? "true" : "false");

			/* Written only when set, so the many ungated boxes keep the
			   exact shape they had before this field existed. */
			if (record.requiresInteract)
			{
				output << ",\n      \"requiresInteract\": true";
			}

			output << ",\n      \"events\": [";

			for (size_t eventIndex = 0; eventIndex < record.triggerEvents.size(); ++eventIndex)
			{
				const WORLD_TRIGGER_EVENT& event = record.triggerEvents[eventIndex];
				output << (0u == eventIndex ? "\n" : ",\n") << "        { \"type\": \""
					   << TriggerEventKind_ToString(event.eKind) << "\"";

				if (WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER == event.eKind)
				{
					output << ", \"targetPosition\": [" << event.targetPosition.x << ", " << event.targetPosition.y
						   << ", " << event.targetPosition.z << "], "
						   << "\"durationSeconds\": " << event.durationSeconds << ", "
						   << "\"arcHeight\": " << event.arcHeight;

					if (!event.koukuHudMode.empty())
					{
						output << ", \"koukuHudMode\": \"" << event.koukuHudMode << "\"";
					}

					if (!event.trackMoveStyle.empty())
					{
						output << ", \"trackMove\": { \"style\": \"" << event.trackMoveStyle
							   << "\", \"facingYawDegrees\": " << event.trackMoveFacingYawDegrees << ", \"samples\": [";

						for (size_t sampleIndex = 0u; sampleIndex < event.trackMoveSamples.size(); ++sampleIndex)
						{
							const auto& sample = event.trackMoveSamples[sampleIndex];
							output << (0u == sampleIndex ? "" : ", ") << "{ \"timeMs\": " << sample.timeMs
								   << ", \"position\": [" << sample.position.x << ", " << sample.position.y << ", "
								   << sample.position.z << "] }";
						}

						output << "] }";
					}
				}
				else if (WORLD_TRIGGER_EVENT_KIND::CHANGE_LEVEL == event.eKind)
				{
					output << ", \"targetWorldId\": \"" << WorldId_ToString(event.eTargetWorldId) << '"';

					if (!event.targetId.empty())
					{
						output << ", \"spawnPlacementId\": \"" << CDataJson::Escape(event.targetId) << '"';
					}
				}
				else if (WORLD_TRIGGER_EVENT_KIND::ACTIVATE_SPAWN_GROUP == event.eKind)
				{
					output << ", \"spawnGroupId\": \"" << CDataJson::Escape(event.targetId) << '"';
				}
				else if (WORLD_TRIGGER_EVENT_KIND::ACTIVATE_ENCOUNTER == event.eKind)
				{
					output << ", \"targetPlacementId\": \"" << CDataJson::Escape(event.targetId) << '"';
				}
				else if (WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE == event.eKind)
				{
					output << ", \"sequenceInstanceId\": \"" << CDataJson::Escape(event.targetId) << '"';
				}
				else if (WORLD_TRIGGER_EVENT_KIND::CLAIM_CARD_MAZE_TELESCOPE == event.eKind)
				{
					output << ", \"targetId\": \"" << CDataJson::Escape(event.targetId) << '"';
				}
				else
				{
					output << ", \"targetId\": \"" << CDataJson::Escape(event.targetId) << "\", \"value\": ";

					if (WORLD_TRIGGER_EVENT_KIND::SET_CONDITION == event.eKind)
					{
						output << (event.conditionValue ? "true" : "false");
					}
					else
					{
						output << '"' << DestroyableState_ToString(event.eDestroyableState) << '"';
					}
				}

				output << " }";
			}

			output << (record.triggerEvents.empty() ? "]" : "\n      ]");
		}
		else if (WORLD_PLACEMENT_KIND::DESTROYABLE == record.eKind)
		{
			output << ",\n      \"deployRuntimePlacementId\": \"" << record.deployRuntimePlacementId << "\",\n"
				   << "      \"initialState\": \"" << DestroyableState_ToString(record.eInitialState) << "\"";
		}

		output << "\n    }";
	}

	output << (sorted.empty() ? "]\n" : "\n  ]\n") << "}\n";
	output.flush();

	const bool_t writeSucceeded = output.good();
	output.close();

	if (!writeSucceeded || !CommitTemporaryFile(path, temporary))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = "Failed to commit gameplay document atomically";
		return false;
	}

	outStatus = "Saved gameplay placements: " + std::to_string(sorted.size());

	return true;
}

// normalized를 m_Placements의 끝에 추가한다.
bool_t CWorldGameplayDocument::Add(const WORLD_GAMEPLAY_PLACEMENT& placement, string& outStatus)
{
	WORLD_GAMEPLAY_PLACEMENT normalized = placement;

	if (WORLD_PLACEMENT_KIND::PLAYER_SPAWN == normalized.eKind)
	{
		normalized.archetypeId.clear();
		normalized.encounterId.clear();
	}

	if (WORLD_PLACEMENT_KIND::TRIGGER_BOX == normalized.eKind ||
		WORLD_PLACEMENT_KIND::COLLISION_BOX == normalized.eKind ||
		WORLD_PLACEMENT_KIND::DESTROYABLE == normalized.eKind)
	{
		normalized.archetypeId.clear();
		normalized.encounterId.clear();
	}

	// 판단 1. normalized 항목을 m_Placements 끝에 추가해 수집한 순서를 보존한다.
	if (m_Placements.size() >= MAX_PLACEMENT_COUNT || !Is_Valid(normalized) || nullptr != Find(normalized.placementId))
	{
		outStatus = "Gameplay placement is invalid, duplicate, or over limit";
		return false;
	}

	m_Placements.push_back(std::move(normalized));
	Mark_Edited();
	outStatus = "Added gameplay placement: " + placement.placementId;

	return true;
}

// m_Placements.end() 값이 iter와 같은 경우 false를 반환한다. m_Placements에서 iter에 해당하는 항목을 제거한다.
bool_t CWorldGameplayDocument::Remove(const string& placementId)
{
	const auto iter = std::find_if(
		m_Placements.begin(),
		m_Placements.end(),
		[&placementId](const auto& placement)
		{
			return placement.placementId == placementId;
		});

	if (m_Placements.end() == iter)
	{
		return false;
	}

	m_Placements.erase(iter);
	Mark_Edited();

	return true;
}

// m_Placements에서 placementId 값이 placementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
WORLD_GAMEPLAY_PLACEMENT* CWorldGameplayDocument::Find(const string& placementId)
{
	const auto iter = std::find_if(
		m_Placements.begin(),
		m_Placements.end(),
		[&placementId](const auto& placement)
		{
			return placement.placementId == placementId;
		});

	return m_Placements.end() == iter ? nullptr : &*iter;
}

// m_Placements에서 placementId 값이 placementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const WORLD_GAMEPLAY_PLACEMENT* CWorldGameplayDocument::Find(const string& placementId) const
{
	const auto iter = std::find_if(
		m_Placements.begin(),
		m_Placements.end(),
		[&placementId](const auto& placement)
		{
			return placement.placementId == placementId;
		});

	return m_Placements.end() == iter ? nullptr : &*iter;
}

void CWorldGameplayDocument::Mark_Edited()
{
	++m_iRevision;
}

bool_t CWorldGameplayDocument::Is_Valid(const WORLD_GAMEPLAY_PLACEMENT& placement)
{
	// 판단 1. 월드 배치의 종류와 식별·위치 등 필수 입력을 확인하고 플레이어·NPC 스폰에 해당하는 추가 조건을 검사한다.
	const bool_t actorPlacement = WORLD_PLACEMENT_KIND::PLAYER_SPAWN == placement.eKind ||
								  WORLD_PLACEMENT_KIND::NPC == placement.eKind ||
								  WORLD_PLACEMENT_KIND::BOSS == placement.eKind;
	const bool_t hasValidActorReference =
		!actorPlacement || (WORLD_PLACEMENT_KIND::PLAYER_SPAWN == placement.eKind
								? placement.archetypeId.empty() && placement.encounterId.empty()
								: Is_ValidStableId(placement.archetypeId));
	const bool_t hasValidTriggerEvents =
		(!placement.isEnabled && placement.triggerEvents.empty()) ||
		(!placement.triggerEvents.empty() && placement.triggerEvents.size() <= 32u &&
		 std::all_of(
			 placement.triggerEvents.begin(),
			 placement.triggerEvents.end(),
			 [](const WORLD_TRIGGER_EVENT& event)
			 {
				 if (WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER == event.eKind)
				 {
					 return (event.koukuHudMode.empty() || event.koukuHudMode == "MARIO" ||
							 event.koukuHudMode == "MAZE" || event.koukuHudMode == "NONE") &&
							(event.trackMoveStyle.empty() ||
							 (event.trackMoveStyle == "wallClimb" && std::isfinite(event.trackMoveFacingYawDegrees) &&
							  std::abs(event.trackMoveFacingYawDegrees) <= 360.f &&
							  event.trackMoveSamples.size() >= 2u && event.trackMoveSamples.size() <= 181u &&
							  event.trackMoveSamples.front().timeMs == 0u &&
							  std::all_of(
								  event.trackMoveSamples.begin(),
								  event.trackMoveSamples.end(),
								  [](const WORLD_TRIGGER_EVENT::TRACK_MOVE_SAMPLE& sample)
								  {
									  return std::isfinite(sample.position.x) && std::isfinite(sample.position.y) &&
											 std::isfinite(sample.position.z);
								  }) &&
							  std::abs(
								  event.durationSeconds -
								  static_cast<f32_t>(event.trackMoveSamples.back().timeMs) / 1000.f) <= .001f)) &&
							std::isfinite(event.targetPosition.x) && std::isfinite(event.targetPosition.y) &&
							std::isfinite(event.targetPosition.z) && std::abs(event.targetPosition.x) <= 100000.f &&
							std::abs(event.targetPosition.y) <= 100000.f &&
							std::abs(event.targetPosition.z) <= 100000.f && std::isfinite(event.durationSeconds) &&
							event.durationSeconds >= 0.05f && event.durationSeconds <= 10.f &&
							std::isfinite(event.arcHeight) && event.arcHeight >= 0.f && event.arcHeight <= 1000.f;
				 }

				 if (WORLD_TRIGGER_EVENT_KIND::CHANGE_LEVEL == event.eKind)
				 {
					 return LostArk::Shared::WORLD_ID::BERN == event.eTargetWorldId ||
							LostArk::Shared::WORLD_ID::MAHARAKA == event.eTargetWorldId ||
							LostArk::Shared::WORLD_ID::COLOSSEUM == event.eTargetWorldId ||
							LostArk::Shared::WORLD_ID::VALTAN_ARENA == event.eTargetWorldId ||
							LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA == event.eTargetWorldId;
				 }

				 if (WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE == event.eKind)
				 {
					 /* The referenced instance lives in the Area's world
						   sequence document, which this document cannot see.
						   Shape is checked here; existence is checked when the
						   sequence player admits the instance. */
					 return Is_ValidStableId(event.targetId);
				 }

				 if (WORLD_TRIGGER_EVENT_KIND::CLAIM_CARD_MAZE_TELESCOPE == event.eKind)
				 {
					 /* The claim box is the hammer's strike volume; the publisher
						   and the Server both refuse it outside the Kouku arena. */
					 return Is_ValidStableId(event.targetId);
				 }

				 return WORLD_TRIGGER_EVENT_KIND::END != event.eKind && Is_ValidStableId(event.targetId) &&
						(WORLD_TRIGGER_EVENT_KIND::SET_CONDITION == event.eKind ||
						 WORLD_DESTROYABLE_STATE::END != event.eDestroyableState);
			 }));
	const bool_t hasValidTrigger =
		WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement.eKind ||
		(std::isfinite(placement.halfExtents.x) && std::isfinite(placement.halfExtents.y) &&
		 std::isfinite(placement.halfExtents.z) && placement.halfExtents.x > 0.f && placement.halfExtents.x <= 1000.f &&
		 placement.halfExtents.y > 0.f && placement.halfExtents.y <= 1000.f && placement.halfExtents.z > 0.f &&
		 placement.halfExtents.z <= 1000.f && hasValidTriggerEvents);
	const bool_t hasValidCollision =
		WORLD_PLACEMENT_KIND::COLLISION_BOX != placement.eKind ||
		(std::isfinite(placement.halfExtents.x) && std::isfinite(placement.halfExtents.y) &&
		 std::isfinite(placement.halfExtents.z) && placement.halfExtents.x > 0.f && placement.halfExtents.x <= 1000.f &&
		 placement.halfExtents.y > 0.f && placement.halfExtents.y <= 1000.f && placement.halfExtents.z > 0.f &&
		 placement.halfExtents.z <= 1000.f && placement.triggerEvents.empty());
	const bool_t hasValidDestroyable =
		WORLD_PLACEMENT_KIND::DESTROYABLE != placement.eKind ||
		(0u != placement.deployRuntimePlacementId && WORLD_DESTROYABLE_STATE::END != placement.eInitialState);
	const bool_t hasValidNpcBehavior =
		WORLD_PLACEMENT_KIND::NPC == placement.eKind
			? (!placement.npcBehavior.has_value() || Is_ValidNpcBehavior(*placement.npcBehavior))
			: !placement.npcBehavior.has_value();
	const bool_t hasValidNpcIdleClip = WORLD_PLACEMENT_KIND::NPC == placement.eKind
										   ? (placement.npcIdleClip.empty() || Is_ValidClipName(placement.npcIdleClip))
										   : placement.npcIdleClip.empty();

	return WORLD_PLACEMENT_KIND::END != placement.eKind && Is_ValidStableId(placement.placementId) &&
		   hasValidActorReference && hasValidTrigger && hasValidCollision && hasValidDestroyable &&
		   hasValidNpcBehavior && hasValidNpcIdleClip &&
		   (!actorPlacement || placement.encounterId.empty() || Is_ValidStableId(placement.encounterId)) &&
		   std::isfinite(placement.position.x) && std::isfinite(placement.position.y) &&
		   std::isfinite(placement.position.z) && std::isfinite(placement.yawDegrees) &&
		   std::abs(placement.position.x) <= 100000.f && std::abs(placement.position.y) <= 100000.f &&
		   std::abs(placement.position.z) <= 100000.f && std::abs(placement.yawDegrees) <= 360000.f;
}

// kind의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_PLACEMENT_KIND::PLAYER_SPAWN은 "playerSpawn"에 대응한다.
// 호출 위치 · CWorldGameplayDocument::Save
const char_t* CWorldGameplayDocument::Kind_ToString(const WORLD_PLACEMENT_KIND kind)
{
	// 판단 1. kind의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_PLACEMENT_KIND::PLAYER_SPAWN에는 "playerSpawn"이 대응한다.
	switch (kind)
	{
	case WORLD_PLACEMENT_KIND::PLAYER_SPAWN:
		return "playerSpawn";
	case WORLD_PLACEMENT_KIND::NPC:
		return "npc";
	case WORLD_PLACEMENT_KIND::BOSS:
		return "boss";
	case WORLD_PLACEMENT_KIND::TRIGGER_BOX:
		return "triggerBox";
	case WORLD_PLACEMENT_KIND::COLLISION_BOX:
		return "collisionBox";
	case WORLD_PLACEMENT_KIND::DESTROYABLE:
		return "destroyable";
	default:
		return "invalid";
	}
}

// value의 "playerSpawn" 토큰을 WORLD_PLACEMENT_KIND::PLAYER_SPAWN로 해석해 outKind에 기록한다.
bool_t CWorldGameplayDocument::Try_ParseKind(const string& value, WORLD_PLACEMENT_KIND& outKind)
{
	// 판단 1. 배치 종류에 따라 생성하거나 검사할 대상이 달라진다. 저장 문자열을 플레이어 시작점, NPC, 보스, 영역 등 런타임 종류에 연결한다.
	if ("playerSpawn" == value)
	{
		outKind = WORLD_PLACEMENT_KIND::PLAYER_SPAWN;
	}
	else if ("npc" == value)
	{
		outKind = WORLD_PLACEMENT_KIND::NPC;
	}
	else if ("boss" == value)
	{
		outKind = WORLD_PLACEMENT_KIND::BOSS;
	}
	else if ("triggerBox" == value)
	{
		outKind = WORLD_PLACEMENT_KIND::TRIGGER_BOX;
	}
	else if ("collisionBox" == value)
	{
		outKind = WORLD_PLACEMENT_KIND::COLLISION_BOX;
	}
	else if ("destroyable" == value)
	{
		outKind = WORLD_PLACEMENT_KIND::DESTROYABLE;
	}
	else
	{
		return false;
	}

	return true;
}

// kind의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER은 "movePlayer"에 대응한다.
// 호출 위치 · CWorldGameplayDocument::Save
const char_t* CWorldGameplayDocument::TriggerEventKind_ToString(const WORLD_TRIGGER_EVENT_KIND kind)
{
	// 판단 1. kind의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER에는 "movePlayer"이 대응한다.
	switch (kind)
	{
	case WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER:
		return "movePlayer";
	case WORLD_TRIGGER_EVENT_KIND::CHANGE_LEVEL:
		return "changeLevel";
	case WORLD_TRIGGER_EVENT_KIND::ACTIVATE_SPAWN_GROUP:
		return "activateSpawnGroup";
	case WORLD_TRIGGER_EVENT_KIND::ACTIVATE_ENCOUNTER:
		return "activateEncounter";
	case WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE:
		return "playSequence";
	case WORLD_TRIGGER_EVENT_KIND::SET_CONDITION:
		return "setCondition";
	case WORLD_TRIGGER_EVENT_KIND::SET_DESTROYABLE_STATE:
		return "setDestroyableState";
	case WORLD_TRIGGER_EVENT_KIND::CLAIM_CARD_MAZE_TELESCOPE:
		return "claimCardMazeTelescope";
	default:
		return "invalid";
	}
}

// value의 "movePlayer" 토큰을 WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER로 해석해 outKind에 기록한다.
bool_t CWorldGameplayDocument::Try_ParseTriggerEventKind(const string& value, WORLD_TRIGGER_EVENT_KIND& outKind)
{
	// 판단 1. 트리거가 발동했을 때 발행할 명령은 이벤트 종류로 정한다. 이동과 레벨 전환, 소환, 연출 재생을 같은 동작으로 취급하지 않는다.
	if ("movePlayer" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER;
	}
	else if ("changeLevel" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::CHANGE_LEVEL;
	}
	else if ("activateSpawnGroup" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::ACTIVATE_SPAWN_GROUP;
	}
	else if ("activateEncounter" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::ACTIVATE_ENCOUNTER;
	}
	else if ("playSequence" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE;
	}
	else if ("setCondition" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::SET_CONDITION;
	}
	else if ("setDestroyableState" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::SET_DESTROYABLE_STATE;
	}
	else if ("claimCardMazeTelescope" == value)
	{
		outKind = WORLD_TRIGGER_EVENT_KIND::CLAIM_CARD_MAZE_TELESCOPE;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 위치 · CWorldGameplayDocument::Save
// 열거값을 WORLD_ID::BERN → "BERN", WORLD_ID::VALTAN_ARENA → "VALTAN_ARENA" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char_t* CWorldGameplayDocument::WorldId_ToString(const LostArk::Shared::WORLD_ID worldId)
{
	// 판단 1. worldId의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_ID::BERN에는 "BERN"이 대응한다.
	switch (worldId)
	{
	case WORLD_ID::BERN:
		return "BERN";
	case WORLD_ID::VALTAN_ARENA:
		return "VALTAN_ARENA";
	case WORLD_ID::KOUKUSAYDON_ARENA:
		return "KOUKUSAYDON_ARENA";
	case WORLD_ID::MAHARAKA:
		return "MAHARAKA";
	case WORLD_ID::COLOSSEUM:
		return "COLOSSEUM";
	default:
		return "invalid";
	}
}

// value의 "BERN" 토큰을 WORLD_ID::BERN로 해석해 outWorldId에 기록한다.
bool_t CWorldGameplayDocument::Try_ParseWorldId(const string& value, LostArk::Shared::WORLD_ID& outWorldId)
{
	// 판단 1. 파일이 저장한 월드 이름을 런타임 레벨 ID로 해석한다. 알려진 월드 값만 이후 배치와 전환에 사용할 수 있다.
	if ("BERN" == value)
	{
		outWorldId = WORLD_ID::BERN;
	}
	else if ("VALTAN_ARENA" == value)
	{
		outWorldId = WORLD_ID::VALTAN_ARENA;
	}
	else if ("KOUKUSAYDON_ARENA" == value)
	{
		outWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
	}
	else if ("MAHARAKA" == value)
	{
		outWorldId = WORLD_ID::MAHARAKA;
	}
	else if ("COLOSSEUM" == value)
	{
		outWorldId = WORLD_ID::COLOSSEUM;
	}
	else
	{
		return false;
	}

	return true;
}

// state의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_DESTROYABLE_STATE::INTACT은 "INTACT"에 대응한다.
// 호출 위치 · CWorldGameplayDocument::Save
const char_t* CWorldGameplayDocument::DestroyableState_ToString(const WORLD_DESTROYABLE_STATE state)
{
	// 판단 1. state의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_DESTROYABLE_STATE::INTACT에는 "INTACT"이 대응한다.
	switch (state)
	{
	case WORLD_DESTROYABLE_STATE::INTACT:
		return "INTACT";
	case WORLD_DESTROYABLE_STATE::FRACTURED:
		return "FRACTURED";
	case WORLD_DESTROYABLE_STATE::DESPAWNED:
		return "DESPAWNED";
	default:
		return "invalid";
	}
}

// value의 "INTACT" 토큰을 WORLD_DESTROYABLE_STATE::INTACT로 해석해 outState에 기록한다.
bool_t CWorldGameplayDocument::Try_ParseDestroyableState(const string& value, WORLD_DESTROYABLE_STATE& outState)
{
	// 판단 1. 멀쩡한 상태와 파손·제거 상태는 같은 오브젝트 ID에서도 다른 표현을 요구한다. 저장된 상태를 명시적인 enum으로 구분한다.
	if ("INTACT" == value)
	{
		outState = WORLD_DESTROYABLE_STATE::INTACT;
	}
	else if ("FRACTURED" == value)
	{
		outState = WORLD_DESTROYABLE_STATE::FRACTURED;
	}
	else if ("DESPAWNED" == value)
	{
		outState = WORLD_DESTROYABLE_STATE::DESPAWNED;
	}
	else
	{
		return false;
	}

	return true;
}

// mode의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_NPC_BEHAVIOR_MODE::STATIONARY은 "stationary"에 대응한다.
// 호출 위치 · CWorldGameplayDocument::Save
const char_t* CWorldGameplayDocument::NpcBehaviorMode_ToString(const WORLD_NPC_BEHAVIOR_MODE mode)
{
	// 판단 1. mode의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_NPC_BEHAVIOR_MODE::STATIONARY에는 "stationary"이 대응한다.
	switch (mode)
	{
	case WORLD_NPC_BEHAVIOR_MODE::STATIONARY:
		return "stationary";
	case WORLD_NPC_BEHAVIOR_MODE::PATROL:
		return "patrol";
	case WORLD_NPC_BEHAVIOR_MODE::WANDER:
		return "wander";
	default:
		return "invalid";
	}
}

// value의 "stationary" 토큰을 WORLD_NPC_BEHAVIOR_MODE::STATIONARY로 해석해 outMode에 기록한다.
bool_t CWorldGameplayDocument::Try_ParseNpcBehaviorMode(const string& value, WORLD_NPC_BEHAVIOR_MODE& outMode)
{
	// 판단 1. 정지·순찰·배회는 NPC가 이동 목표를 얻는 방식이 다르다. 행동 모드 문자열을 해당 런타임 모드로 옮긴다.
	if ("stationary" == value)
	{
		outMode = WORLD_NPC_BEHAVIOR_MODE::STATIONARY;
	}
	else if ("patrol" == value)
	{
		outMode = WORLD_NPC_BEHAVIOR_MODE::PATROL;
	}
	else if ("wander" == value)
	{
		outMode = WORLD_NPC_BEHAVIOR_MODE::WANDER;
	}
	else
	{
		return false;
	}

	return true;
}

// mode의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_NPC_ROUTE_MODE::LOOP은 "loop"에 대응한다.
// 호출 위치 · CWorldGameplayDocument::Save
const char_t* CWorldGameplayDocument::NpcRouteMode_ToString(const WORLD_NPC_ROUTE_MODE mode)
{
	// 판단 1. mode의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_NPC_ROUTE_MODE::LOOP에는 "loop"이 대응한다.
	switch (mode)
	{
	case WORLD_NPC_ROUTE_MODE::LOOP:
		return "loop";
	case WORLD_NPC_ROUTE_MODE::PING_PONG:
		return "pingPong";
	case WORLD_NPC_ROUTE_MODE::ONCE:
		return "once";
	default:
		return "invalid";
	}
}

// value의 "loop" 토큰을 WORLD_NPC_ROUTE_MODE::LOOP로 해석해 outMode에 기록한다.
bool_t CWorldGameplayDocument::Try_ParseNpcRouteMode(const string& value, WORLD_NPC_ROUTE_MODE& outMode)
{
	// 판단 1. 경로 끝에서 처음으로 돌아갈지, 역방향으로 갈지, 멈출지는 경로의 반복 모드가 결정한다.
	if ("loop" == value)
	{
		outMode = WORLD_NPC_ROUTE_MODE::LOOP;
	}
	else if ("pingPong" == value)
	{
		outMode = WORLD_NPC_ROUTE_MODE::PING_PONG;
	}
	else if ("once" == value)
	{
		outMode = WORLD_NPC_ROUTE_MODE::ONCE;
	}
	else
	{
		return false;
	}

	return true;
}

// selection의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_NPC_ACTION_SELECTION::SEQUENCE은 "sequence"에 대응한다.
// 호출 위치 · CWorldGameplayDocument::Save
const char_t* CWorldGameplayDocument::NpcActionSelection_ToString(const WORLD_NPC_ACTION_SELECTION selection)
{
	// 판단 1. selection의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_NPC_ACTION_SELECTION::SEQUENCE에는 "sequence"이
	// 대응한다.
	switch (selection)
	{
	case WORLD_NPC_ACTION_SELECTION::SEQUENCE:
		return "sequence";
	case WORLD_NPC_ACTION_SELECTION::WEIGHTED:
		return "weighted";
	default:
		return "invalid";
	}
}

// value의 "sequence" 토큰을 WORLD_NPC_ACTION_SELECTION::SEQUENCE로 해석해 outSelection에 기록한다.
bool_t CWorldGameplayDocument::Try_ParseNpcActionSelection(
	const string& value, WORLD_NPC_ACTION_SELECTION& outSelection)
{
	if ("sequence" == value)
	{
		outSelection = WORLD_NPC_ACTION_SELECTION::SEQUENCE;
	}
	else if ("weighted" == value)
	{
		outSelection = WORLD_NPC_ACTION_SELECTION::WEIGHTED;
	}
	else
	{
		return false;
	}

	return true;
}

// NPC의 경로 재생 종류와 행동·순찰 입력이 지원 범위에 있고 내부 참조가 유효한지 검사한다.
bool_t CWorldGameplayDocument::Is_ValidNpcBehavior(const WORLD_NPC_BEHAVIOR& behavior)
{
	const bool_t validRouteMode = WORLD_NPC_ROUTE_MODE::LOOP == behavior.eRouteMode ||
								  WORLD_NPC_ROUTE_MODE::PING_PONG == behavior.eRouteMode ||
								  WORLD_NPC_ROUTE_MODE::ONCE == behavior.eRouteMode;
	const bool_t validActionSelection = WORLD_NPC_ACTION_SELECTION::SEQUENCE == behavior.eActionSelection ||
										WORLD_NPC_ACTION_SELECTION::WEIGHTED == behavior.eActionSelection;

	// 판단 1. behavior.moveSpeed가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 실패 조건 1. 정의되지 않은 행동 모드, 유효하지 않은 기본 수치나 참조는 NPC 행동으로 실행할 수 없다.
	// 실패 조건 2. 선택 시선 대상과 배치 ID도 지정된 경우에만 검사해 잘못된 바인딩을 거절한다.
	if (WORLD_NPC_BEHAVIOR_MODE::END == behavior.eMode || !validRouteMode || !validActionSelection ||
		!std::isfinite(behavior.moveSpeed) || behavior.moveSpeed < 0.1f || behavior.moveSpeed > 10.f ||
		!std::isfinite(behavior.wanderRadius) || 0u == behavior.randomSeed || behavior.startDelayMs > MAX_NPC_TIME_MS ||
		behavior.idleMinMs > behavior.idleMaxMs || behavior.idleMaxMs > MAX_NPC_TIME_MS ||
		behavior.waypoints.size() > MAX_NPC_WAYPOINT_COUNT || behavior.actions.size() > MAX_NPC_ACTION_COUNT ||
		(!behavior.walkClip.empty() && !Is_ValidClipName(behavior.walkClip)) ||
		(!behavior.lookTargetPlacementId.empty() && !Is_ValidStableId(behavior.lookTargetPlacementId)))
	{
		return false;
	}

	if (WORLD_NPC_BEHAVIOR_MODE::STATIONARY == behavior.eMode)
	{
		if (!behavior.waypoints.empty() || 0.f != behavior.wanderRadius)
		{
			return false;
		}
	}
	else if (WORLD_NPC_BEHAVIOR_MODE::PATROL == behavior.eMode)
	{
		if (behavior.waypoints.size() < 2u || 0.f != behavior.wanderRadius || behavior.walkClip.empty())
		{
			return false;
		}
	}
	else if (WORLD_NPC_BEHAVIOR_MODE::WANDER == behavior.eMode)
	{
		if (!behavior.waypoints.empty() || behavior.walkClip.empty() || behavior.wanderRadius < 0.5f ||
			behavior.wanderRadius > 100.f)
		{
			return false;
		}
	}
	else
	{
		return false;
	}

	unordered_set<string> waypointIds;

	for (const WORLD_NPC_WAYPOINT& waypoint : behavior.waypoints)
	{
		// 실패 조건 1. 경유점의 안정적인 ID와 좌표·대기 설정이 유효해야 한다.
		// 실패 조건 2. 시선 각도처럼 선택인 값은 있을 때만 수치 범위를 검사한다.
		if (!Is_ValidStableId(waypoint.waypointId) || !waypointIds.insert(waypoint.waypointId).second ||
			waypoint.waitMs > MAX_NPC_TIME_MS || !std::isfinite(waypoint.position.x) ||
			!std::isfinite(waypoint.position.y) || !std::isfinite(waypoint.position.z) ||
			std::abs(waypoint.position.x) > 100000.f || std::abs(waypoint.position.y) > 100000.f ||
			std::abs(waypoint.position.z) > 100000.f ||
			(waypoint.lookYawDegrees.has_value() &&
			 (!std::isfinite(*waypoint.lookYawDegrees) || std::abs(*waypoint.lookYawDegrees) > 360.f)))
		{
			return false;
		}
	}

	unordered_set<string> actionIds;

	// 판단 2. behavior.actions의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const WORLD_NPC_ACTION& action : behavior.actions)
	{
		// 판단 2-1. action.playbackRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		// 실패 조건 1. 행동 ID·행동 종류와 연결 대상이 같은 NPC 동작 계약 안에 있어야 한다.
		// 실패 조건 2. 재생 시간과 혼합 시간이 허용 범위인지도 검사해 유효하지 않은 전환을 막는다.
		if (!Is_ValidStableId(action.actionId) || action.actionId == "npc.idle" || action.actionId == "npc.move.walk" ||
			!actionIds.insert(action.actionId).second || !Is_ValidClipName(action.clipName) ||
			0u == action.durationMs || action.durationMs > MAX_NPC_TIME_MS || action.waitAfterMs > MAX_NPC_TIME_MS ||
			0u == action.weight || action.weight > 100000u || !std::isfinite(action.playbackRate) ||
			action.playbackRate < 0.1f || action.playbackRate > 4.f || !std::isfinite(action.blendSeconds) ||
			action.blendSeconds < 0.f || action.blendSeconds > 2.f)
		{
			return false;
		}
	}

	return true;
}
NS_END
