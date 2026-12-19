#include "CombatObjectProjectionRuntime.h"
#include "Client_StdDefines.h"
#include <cctype>

// 호출 위치 · CCombatObjectProjectionRuntime::Stage_Spawn
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool Is_StableId(const string& value)
{
	return !value.empty() && value.size() <= LostArk::Shared::MAX_STABLE_NETWORK_ID_BYTES &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char ch)
			   {
				   return 0 != std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.';
			   });
}

// 호출 위치 · CCombatObjectProjectionRuntime::Stage_Snapshot
// object.fPositionX, object.fPositionY, object.fPositionZ, object.fYawDegrees 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool Is_FinitePose(const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& object)
{
	return std::isfinite(object.fPositionX) && std::isfinite(object.fPositionY) && std::isfinite(object.fPositionZ) &&
		   std::isfinite(object.fYawDegrees);
}

NS_BEGIN(Client)
// 대표 호출 위치 · ClientReplication_WaterGun.cpp의 CClientReplication::Apply_WaterGunImpact
// m_Records에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::COMBAT_OBJECT_PROJECTION_RECORD* CCombatObjectProjectionRuntime::Find(
	const LostArk::Shared::COMBAT_OBJECT_ID combatObjectId) const
{
	const auto record = m_Records.find(combatObjectId);

	return record == m_Records.end() ? nullptr : &record->second;
}

// m_Records.size() 값이 LostArk::Shared::MAX_COMBAT_OBJECTS_PER_SNAPSHOT 이상인 경우 false를 반환한다. false 값을 인자 outIsDuplicate에 기록한다. message.iCombatObjectId 값을 outRecord.iCombatObjectId에 대응시켜 기록한다.
bool_t CCombatObjectProjectionRuntime::Stage_Spawn(
	const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& message,
	COMBAT_OBJECT_PROJECTION_RECORD& outRecord,
	bool_t& outIsDuplicate,
	string& outStatus) const
{
	outRecord = {};
	outIsDuplicate = false;

	// 판단 1. message.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 실패 조건 1. 전투 객체·원본 엔티티의 ID와 생성 틱·서버 틱은 실제 실행을 가리켜야 한다.
	// 실패 조건 2. 표현 데이터가 참조하는 정의 리비전까지 유효해야 생성 후보를 준비한다.
	if (message.iCombatObjectId == LostArk::Shared::INVALID_COMBAT_OBJECT_ID ||
		message.iSourceNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID || 0u == message.iSpawnTick ||
		0u == message.iServerTick || static_cast<int32_t>(message.iServerTick - message.iSpawnTick) < 0 ||
		!Is_StableId(message.strCombatObjectArchetypeId) || !Is_StableId(message.strClientVisualId) ||
		!std::isfinite(message.fPositionX) || !std::isfinite(message.fPositionY) ||
		!std::isfinite(message.fPositionZ) || !std::isfinite(message.fYawDegrees) ||
		!std::isfinite(message.fUniformScale) || message.fUniformScale < .01f || message.fUniformScale > 10.f ||
		!message.PinnedDefinitionRevision.Is_Valid())
	{
		outStatus = "Combat-object spawn is malformed";
		return false;
	}

	const auto existing = m_Records.find(message.iCombatObjectId);

	// 판단 2. existing가 m_Records의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (existing != m_Records.end())
	{
		const COMBAT_OBJECT_PROJECTION_RECORD& record = existing->second;
		outIsDuplicate =
			record.iSourceNetEntityId == message.iSourceNetEntityId && record.iSpawnTick == message.iSpawnTick &&
			record.iLastSpawnServerTick == message.iServerTick &&
			record.strCombatObjectArchetypeId == message.strCombatObjectArchetypeId &&
			record.strClientVisualId == message.strClientVisualId && record.fUniformScale == message.fUniformScale &&
			record.Snapshot.fPositionX == message.fPositionX && record.Snapshot.fPositionY == message.fPositionY &&
			record.Snapshot.fPositionZ == message.fPositionZ && record.Snapshot.fYawDegrees == message.fYawDegrees &&
			record.Snapshot.PinnedDefinitionRevision == message.PinnedDefinitionRevision;

		if (!outIsDuplicate)
		{
			outStatus = "Conflicting duplicate combat-object spawn";
		}

		return outIsDuplicate;
	}

	if (m_Records.size() >= LostArk::Shared::MAX_COMBAT_OBJECTS_PER_SNAPSHOT)
	{
		outStatus = "Combat-object projection reached its wire capacity";
		return false;
	}

	outRecord.iCombatObjectId = message.iCombatObjectId;
	outRecord.iSourceNetEntityId = message.iSourceNetEntityId;
	outRecord.iSpawnTick = message.iSpawnTick;
	outRecord.iLastSpawnServerTick = message.iServerTick;
	outRecord.strCombatObjectArchetypeId = message.strCombatObjectArchetypeId;
	outRecord.strClientVisualId = message.strClientVisualId;
	outRecord.fUniformScale = message.fUniformScale;
	outRecord.Snapshot.iCombatObjectId = message.iCombatObjectId;
	outRecord.Snapshot.iSourceNetEntityId = message.iSourceNetEntityId;
	outRecord.Snapshot.fPositionX = message.fPositionX;
	outRecord.Snapshot.fPositionY = message.fPositionY;
	outRecord.Snapshot.fPositionZ = message.fPositionZ;
	outRecord.Snapshot.fYawDegrees = message.fYawDegrees;
	outRecord.Snapshot.PinnedDefinitionRevision = message.PinnedDefinitionRevision;
	outStatus.clear();

	return true;
}

// objects.size() 값이 m_Records.size()와 다른 경우 또는 objects.size() 값이 LostArk::Shared::MAX_COMBAT_OBJECTS_PER_SNAPSHOT 초과인 경우 false를 반환한다.
bool_t CCombatObjectProjectionRuntime::Stage_Snapshot(
	const vector<LostArk::Shared::COMBAT_OBJECT_SNAPSHOT>& objects,
	vector<LostArk::Shared::COMBAT_OBJECT_ID>& outOrderedIds,
	string& outStatus) const
{
	outOrderedIds.clear();

	if (objects.size() != m_Records.size() || objects.size() > LostArk::Shared::MAX_COMBAT_OBJECTS_PER_SNAPSHOT)
	{
		outStatus = "Combat-object full snapshot set does not match lifecycle state";
		return false;
	}

	outOrderedIds.reserve(objects.size());
	LostArk::Shared::COMBAT_OBJECT_ID previous = LostArk::Shared::INVALID_COMBAT_OBJECT_ID;

	// 판단 1. outOrderedIds에 넣을 값은 objects의 각 항목에서 가져온다.
	for (const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& object : objects)
	{
		const auto record = m_Records.find(object.iCombatObjectId);

		// 실패 조건 1. 전체 스냅샷은 각 전투 객체를 한 번만 포함해야 하며 생성 정보가 현재 복제 기록과 충돌하면 안 된다.
		// 실패 조건 2. 충돌한 묶음은 출력 순서 목록을 비우고 진단과 함께 거절한다.
		if (object.iCombatObjectId == LostArk::Shared::INVALID_COMBAT_OBJECT_ID ||
			object.iSourceNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID ||
			(previous != LostArk::Shared::INVALID_COMBAT_OBJECT_ID && !(previous < object.iCombatObjectId)) ||
			!object.PinnedDefinitionRevision.Is_Valid() || !Is_FinitePose(object) || record == m_Records.end() ||
			record->second.iSourceNetEntityId != object.iSourceNetEntityId ||
			record->second.Snapshot.PinnedDefinitionRevision != object.PinnedDefinitionRevision)
		{
			outOrderedIds.clear();
			outStatus = "Combat-object full snapshot is conflicting or non-canonical";
			return false;
		}

		previous = object.iCombatObjectId;
		outOrderedIds.push_back(object.iCombatObjectId);
	}

	outStatus.clear();

	return true;
}
NS_END
