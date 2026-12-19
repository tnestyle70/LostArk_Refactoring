#pragma once

#include "Server_Defines.h"

// 스케줄이 차용할 그룹/웨이브 정의와 룸에 넘길 anchor·monster profile을 사용한다.
#include "SpawnGroupBootstrap.h"

// 성공한 생성 수와 경과 ms를 고정 폭 정수로 보관한다.

// 독립 스폰 스케줄 검사가 개체 수와 생성 결과를 주입한다.

// stable spawnGroup ID 조회와 초기화 진단을 전달한다.

// 그룹별 실행 상태와 현재 웨이브 entry별 생성 완료 횟수를 소유한다.

NS_BEGIN(LostArk::Server)

class CGameRoom;
struct SPAWN_GROUP_ROOM_ACTIONS;

// 스케줄러가 외부 몬스터 저장소의 개체 수와 생성 결과만 확인한다.
class ISpawnGroupEvents
{
public:
	virtual ~ISpawnGroupEvents() = default;
	virtual uint32_t Count_SpawnGroupEntities(const string& id) const = 0;
	virtual bool Spawn_Monster(
		const string& id,
		const SPAWN_GROUP_ENTRY& entry,
		const SPAWN_GROUP_ANCHOR& anchor,
		const MONSTER_RUNTIME_PROFILE& profile,
		uint32_t ordinal) const = 0;
};

// 룸이 웨이브의 순서와 시각을 맡긴다. 몬스터 저장소와 생성 권한은 CGameRoom에 남는다.
// bootstrap의 정의 주소는 스케줄보다 오래 유효해야 한다. 고정 틱을 실행하는 룸 스레드가 순서대로 호출한다.
class CSpawnGroupRuntime final
{
public:
	// 휴면 그룹의 선행 그룹 완료를 검사하고 첫 웨이브를 예약한다. 이 호출 자체는 몬스터를 생성하지 않으며 거절은 상태를 유지한다.
	bool Activate(const string& spawnGroupId);
	// trigger 재진입용 활성화다. DORMANT는 Activate와 같고 COMPLETED는 잔류 개체 수 0과 선행 그룹 완료를 확인한 뒤 다시 시작한다.
	// RUNNING은 바꾸지 않는다. 이 명시적 재시작은 자동 REPEAT policy/지연과 별개이며 false는 스케줄 변경 없음이다.
	bool Activate_Repeat(CGameRoom& room, const string& spawnGroupId);
	// 호출자가 해당 그룹 개체를 먼저 제거한 뒤 스케줄만 초기화한다. 정의 포인터는 유지하고 DORMANT·첫 wave·경과/생성 수를 되돌린다.
	bool Reset_Group(const string& spawnGroupId);
	// Character Select 등의 단일 몬스터 저작 요청이 즉시 생성 여부를 확인한다. 선행 조건·지연 없는 1wave/1entry/1개체만 허용한다.
	// 실제 삽입 성공 뒤에만 스케줄을 RUNNING으로 바꾼다.
	bool Activate_Immediate(CGameRoom& room, const string& spawnGroupId, const CSpawnGroupBootstrap& bootstrap);

	// 초 단위의 고정 간격을 최소 1ms로 반올림한다. 실패한 생성은 횟수에 포함하지 않는다.
	void Update(CGameRoom& room, float fixedDeltaSeconds, const CSpawnGroupBootstrap& bootstrap);

	// 스케줄 완료 상태만 조회한다. TIMER로 끝난 그룹에는 아직 개체가 남아 있을 수 있다.
	bool Is_Completed(const string& spawnGroupId) const;
	// 중복 활성화 요청과 빈 Mario stage 정리가 휴면 여부를 읽는다. 미등록은 false다.
	bool Is_ActiveOrCompleted(const string& spawnGroupId) const;

public:
	// 독립 스케줄 검사는 가상 시계와 수량을 주입한다. 실제 룸과 같은 웨이브 전이 로직을 사용한다.
	using ACTIVE_COUNT_QUERY = function<uint32_t(const string&)>;
	using SPAWN_CALLBACK = function<bool(
		const string&, const SPAWN_GROUP_ENTRY&, const SPAWN_GROUP_ANCHOR&, const MONSTER_RUNTIME_PROFILE&, uint32_t)>;

	bool Activate_Repeat(const string& spawnGroupId, const ISpawnGroupEvents& events);
	bool Activate_Immediate(
		const string& spawnGroupId, const CSpawnGroupBootstrap& bootstrap, const ISpawnGroupEvents& events);
	void Update(float fixedDeltaSeconds, const CSpawnGroupBootstrap& bootstrap, const ISpawnGroupEvents& events);

	bool Activate_Repeat(const string& spawnGroupId, const ACTIVE_COUNT_QUERY& activeCount);
	bool Activate_Immediate(
		const string& spawnGroupId, const CSpawnGroupBootstrap& bootstrap, const SPAWN_CALLBACK& spawn);
	void Update(
		float fixedDeltaSeconds,
		const CSpawnGroupBootstrap& bootstrap,
		const ACTIVE_COUNT_QUERY& activeCount,
		const SPAWN_CALLBACK& spawn);

private:
	// 스케줄의 휴면/진행/완료다. 몬스터 생존 판정은 이 enum이 아니라 룸의 개체 수로 따로 확인한다.
	enum class GROUP_STATE
	{
		DORMANT,
		RUNNING,
		COMPLETED
	};

	// 정의는 bootstrap을 차용하고 실행 커서/시간/생성 횟수만 소유한다. 웨이브 전환 때 Begin_Wave가 시간과 entry 횟수를 초기화한다.
	// 스폰 그룹 정의를 차용하고 활성 단계·웨이브·누적 시간과 항목별 생성 수를 보관한다. 다음 틱에서 남은 생성 작업을 이어 간다.
	struct RUNTIME_GROUP final
	{
		const SPAWN_GROUP_DEFINITION* pDefinition = nullptr;
		GROUP_STATE eState = GROUP_STATE::DORMANT;
		size_t iWaveIndex = 0;
		uint64_t iElapsedMs = 0;
		vector<uint32_t> SpawnedByEntry;
	};

	bool Start_Repeat(const string& spawnGroupId, const SPAWN_GROUP_ROOM_ACTIONS& room);
	bool Start_Immediate(
		const string& spawnGroupId, const CSpawnGroupBootstrap& bootstrap, const SPAWN_GROUP_ROOM_ACTIONS& room);
	void Update_Waves(
		float fixedDeltaSeconds, const CSpawnGroupBootstrap& bootstrap, const SPAWN_GROUP_ROOM_ACTIONS& room);

	RUNTIME_GROUP* Find(const string& spawnGroupId);
	const RUNTIME_GROUP* Find(const string& spawnGroupId) const;
	// 현재 wave index는 호출자가 결정한다. 이 helper는 경과 ms와 entry별 생성 수만 초기화하며 개체/상태 enum을 변경하지 않는다.
	static void Begin_Wave(RUNTIME_GROUP& group);

private:
	vector<RUNTIME_GROUP> m_Groups;

public:
	// 룸 초기화/리셋이 그룹과 참조를 지역 목록으로 검사한다. false는 기존 스케줄을 유지하고 outStatus를 남긴다.
	// 성공하면 모든 그룹을 DORMANT로 다시 만들며 기존 몬스터 제거는 호출자가 담당한다.
	bool Initialize(const CSpawnGroupBootstrap& bootstrap, string& outStatus);
};

NS_END
