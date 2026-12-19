// 클릭·방 핑의 World 이펙트 handle과 표시 시간을 관리한다.
#include "ClickMoveEffect.h"
#include "Client_StdDefines.h"

// 이동 표시의 대상 Character를 weak_ptr로 연결한다.
#include "Character.h"
// 복제 player의 유효·생존·패턴 구속 상태로 이동 표시를 중지한다.
#include "CombatHUDViewModel.h"
// 현재 Level을 조회해 다른 Level로 넘어간 표시를 정리한다.
#include "GameInstance.h"
#include "Transform.h"

// 위치·delta의 유한값을 검사한다. string_view는 aura asset ID를 분류할 때 쓴다.
#include <cmath>

static constexpr const char* CLICK_EFFECT_ID = "effect.world.mouse_click";
static constexpr const char* DESTINATION_EFFECT_ID = "effect.world.move_destination";
static constexpr f32_t CLICK_DURATION_SECONDS = 1.2f;
static constexpr const char* PING_EFFECT_ID = "effect.world.ping";
static constexpr const char* PENDING_EFFECT_ID = "effect.world.target_reticle";
static constexpr f32_t PING_DURATION_SECONDS = 3.f;

NS_BEGIN(Client)

// 생성 시 CGameObject를 초기화해 인스턴스가 이어 사용할 상태를 준비한다. 초기화 입력은 std::move이다.
CClickMoveEffect::CClickMoveEffect(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject(std::move(pDevice), std::move(pContext))
{
}

CClickMoveEffect::CClickMoveEffect(const CClickMoveEffect& prototype) : CGameObject(prototype)
{
}

CClickMoveEffect::~CClickMoveEffect()
{
	Clear();
}

// 호출 위치 · CClickMoveEffect::Queue_LevelResources
// 레벨 종류가 레벨별 마커를 표시하는 캐릭터 선택·베른 등 지원 목록에 있는지 판정한다.
bool_t CClickMoveEffect::Uses_LevelMarkers(const LEVEL level)
{
	return LEVEL::CHARACTER_SELECT == level || LEVEL::BERN == level || LEVEL::VALTAN_ARENA == level ||
		   LEVEL::KOUKUSAYDON_ARENA == level || LEVEL::DEVELOPMENT == level || LEVEL::MAHARAKA == level ||
		   LEVEL::COLOSSEUM == level;
}

// 호출 위치 · CLevel_Loading::Advance_TargetEffectPreparation(Loading_EffectTargets.cpp)
vector<string> CClickMoveEffect::Queue_LevelResources(const LEVEL level)
{
	vector<string> accepted;

	if (!Uses_LevelMarkers(level))
	{
		return accepted;
	}

	const bool isRaid = LEVEL::KOUKUSAYDON_ARENA == level || LEVEL::VALTAN_ARENA == level;

	// 판단 1. 선택적 장식을 각각 준비해 한 asset의 실패가 다른 장식의 준비를 중단하지 않게 한다.
	// 준비 실패는 로그로만 남기고 수락한 target 목록을 계속 모은다.
	for (const char* id :
		 {CLICK_EFFECT_ID,
		  DESTINATION_EFFECT_ID,
		  PING_EFFECT_ID,
		  PENDING_EFFECT_ID,
		  "effect.world.entry_aura",
		  "effect.world.entry_aura.active",
		  "effect.world.respawn_aura"})
	{
		if (string_view(id).find("aura") != string_view::npos && !isRaid)
		{
			continue;
		}

		if (id == DESTINATION_EFFECT_ID && !isRaid && LEVEL::MAHARAKA != level)
		{
			continue;
		}

		vector<string> target;
		string status;

		if (CEffectPresentationService::Queue_ProductTargets_Priority({id}, target, status))
		{
			accepted.insert(accepted.end(), target.begin(), target.end());
		}
		else
		{
			OutputDebugStringA(("[ClickMoveEffect] Optional preparation isolated: " + status + "\n").c_str());
		}
	}

	return accepted;
}

// PlayerController가 요청한 클릭과 방에서 받은 핑은 수명이 다르다. 이 객체는 시간과 핸들만 관리한다.
void CClickMoveEffect::Update_Late(const f32_t fTimeDelta)
{
	// 판단 1. 레벨을 떠나면 양쪽을 정리한다. 플레이어만 사라지거나 구속됐다면 방 핑은 남긴다.
	if (CGameInstance::Get().Get_CurrentLevelID() != m_iLevelIndex)
	{
		Clear();
		return;
	}

	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	if (m_pCharacter.expired() || !player.isValid || !player.iCurrentHp || player.isPatternBound)
	{
		Clear_Move();
	}

	// 판단 2. 소유자 정리까지 마친 뒤 유효한 초 단위 입력만 두 시계에 반영한다.
	if (!std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	// 판단 3. 먼저 만료한 핑을 모두 중지한다. Play_Ping은 가장 오래된 항목부터 교체하므로 남은 순서를 보존한다.
	for (auto& ping : m_RoomPings)
	{
		ping.fSeconds += fTimeDelta;

		if (ping.fSeconds >= PING_DURATION_SECONDS)
		{
			CEffectPresentationService::Stop_WorldRoot(ping.Handle);
			ping.Handle = {};
		}
	}

	auto next = m_RoomPings.begin();

	for (auto current = m_RoomPings.begin(); current != m_RoomPings.end(); ++current)
	{
		if (!current->Handle.Is_Valid())
		{
			continue;
		}

		if (next != current)
		{
			*next = std::move(*current);
		}

		++next;
	}

	m_RoomPings.erase(next, m_RoomPings.end());

	// 판단 4. 방 핑은 생성 후 3초, 이동 클릭은 최근 클릭을 교체한 순간부터 1.2초를 센다.
	m_fClickSeconds += fTimeDelta;

	if (m_ClickHandle.Is_Valid() && m_fClickSeconds >= CLICK_DURATION_SECONDS)
	{
		Clear_Move();
	}
}

// 이펙트 서비스의 실제 렌더 객체가 그리므로 여기서는 성공만 반환한다.
// GameObject.cpp의 CGameObject::Render_Group이 이 객체의 Render를 가상 호출해 현재 그룹의 그리기를 수행한다.
HRESULT CClickMoveEffect::Render()
{
	return S_OK;
}

// 지원 Level만 저장한다. 여기서는 이펙트 자원을 만들지 않는다.
// 직접 호출 · CPlayerController::Initialize_ClickMoveEffect(PlayerController.cpp)
bool_t CClickMoveEffect::Initialize_Effects(const uint32_t levelIndex)
{
	// 판단 1. 미지원 레벨이면 이전 레벨과 핸들을 유지한다.
	if (levelIndex >= ETOUI(LEVEL::END) || !Uses_LevelMarkers(static_cast<LEVEL>(levelIndex)))
	{
		return false;
	}

	m_iLevelIndex = levelIndex;

	return true;
}

void CClickMoveEffect::Play(const float3_t& worldPosition, const shared_ptr<CCharacter>& character)
{
	// 판단 1. 유효한 현재 Level과 플레이어일 때 이전 클릭을 중지하고 새 클릭 피드백을 생성한다.
	if (!character || CGameInstance::Get().Get_CurrentLevelID() != m_iLevelIndex || !std::isfinite(worldPosition.x) ||
		!std::isfinite(worldPosition.y) || !std::isfinite(worldPosition.z))
	{
		return;
	}

	// Controller는 Request_MoveGoal 송신 성공 뒤 호출한다.
	// Server의 경로·도착점 승인은 이후 복제 상태로 확인한다.
	m_pCharacter = character;
	float4x4_t rootWorld{};

	// 피킹한 표면 위 Y 0.035에 루트를 두어 표면과 겹침을 줄인다.
	XMStoreFloat4x4(&rootWorld, XMMatrixTranslation(worldPosition.x, worldPosition.y + 0.035f, worldPosition.z));
	m_fClickSeconds = 0.f;
	CEffectPresentationService::Stop_WorldRoot(m_ClickHandle);
	m_ClickHandle = {};
	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = m_iLevelIndex;
	desc.strPlacementId = "player.move.click";
	desc.strEffectAssetId = CLICK_EFFECT_ID;
	desc.RootWorld = rootWorld;
	string status;

	if (!CEffectPresentationService::Spawn_LevelPlacement(desc, m_ClickHandle, status))
	{
		Report_Failure(status);
	}
}

// PlayerController가 받은 방 핑을 발신자·순번별 배치로 만든다. 한도를 넘으면 가장 오래된 핑을 먼저 중지한다.
// 직접 호출 · CPlayerController::Update(PlayerController.cpp)
void CClickMoveEffect::Play_Ping(const float3_t& worldPosition, const uint32_t senderId, const uint32_t sequence)
{
	if (CGameInstance::Get().Get_CurrentLevelID() != m_iLevelIndex)
	{
		return;
	}

	const float3_t position{worldPosition.x, worldPosition.y + 0.035f, worldPosition.z};
	ROOM_PING_MARKER staged;
	const auto placement = "player.ping." + std::to_string(senderId) + "." + std::to_string(sequence);

	// 판단 1. 새 핑 생성에 실패했을 때 기존 목록에서 가장 오래된 핑을 잃지 않도록 성공 후에만 교체한다.
	if (!Spawn_Marker(PING_EFFECT_ID, placement.c_str(), position, staged.Handle))
	{
		return;
	}

	if (m_RoomPings.size() >= 64u)
	{
		CEffectPresentationService::Stop_WorldRoot(m_RoomPings.front().Handle);
		m_RoomPings.erase(m_RoomPings.begin());
	}

	m_RoomPings.push_back(std::move(staged));
}

// 클릭 이펙트를 중지하고 플레이어의 비소유 연결을 비운다.
void CClickMoveEffect::Clear_Move()
{
	CEffectPresentationService::Stop_WorldRoot(m_ClickHandle);
	m_ClickHandle = {};
	m_pCharacter.reset();
}

// 소멸·Level 변경 시 클릭과 모든 방 핑을 중지한다.
void CClickMoveEffect::Clear()
{
	Clear_Move();

	for (auto& ping : m_RoomPings)
	{
		CEffectPresentationService::Stop_WorldRoot(ping.Handle);
	}

	m_RoomPings.clear();
}

void CClickMoveEffect::Report_Failure(const string& status)
{
	if (status == m_strLastFailure)
	{
		return;
	}

	m_strLastFailure = status;
	OutputDebugStringA(("[ClickMoveEffect] Cosmetic feedback isolated: " + status + "\n").c_str());
}

// 유효 위치의 임시 이펙트 생성이 성공해야 기존 handle을 교체한다.
// 호출 위치 · CClickMoveEffect::Play_Ping
bool_t CClickMoveEffect::Spawn_Marker(
	const char* effectId,
	const char* placementId,
	const float3_t& position,
	EFFECT_WORLD_ROOT_HANDLE& handle,
	const bool_t sustained)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		return false;
	}

	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = m_iLevelIndex;
	desc.strPlacementId = placementId;
	desc.strEffectAssetId = effectId;
	desc.bOwnerSustainedSourceLoops = sustained;
	XMStoreFloat4x4(&desc.RootWorld, XMMatrixTranslation(position.x, position.y, position.z));
	EFFECT_WORLD_ROOT_HANDLE staged;
	string status;

	if (!CEffectPresentationService::Spawn_LevelPlacement(desc, staged, status))
	{
		Report_Failure(status);
		return false;
	}

	CEffectPresentationService::Stop_WorldRoot(handle);
	handle = staged;

	return true;
}

HRESULT CClickMoveEffect::Initialize_Prototype()
{
	return S_OK;
}

HRESULT CClickMoveEffect::Initialize(void* pArg)
{
	return __super::Initialize(pArg);
}

// 원형 초기화 실패는 임시 객체를 정리하고 nullptr로 반환한다.
unique_ptr<Client::CClickMoveEffect> CClickMoveEffect::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance = unique_ptr<CClickMoveEffect>(new CClickMoveEffect(std::move(pDevice), std::move(pContext)));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		return nullptr;
	}

	return instance;
}

// 기반 객체와 장치 참조를 복사하고 인스턴스를 초기화한다. 실패는 nullptr다.
// 가상 호출 경로 · CClickMoveEffect::Clone(ClickMoveEffect.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CClickMoveEffect::Clone(void* pArg)
{
	auto instance = shared_ptr<CClickMoveEffect>(new CClickMoveEffect(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(pArg)))
	{
		return nullptr;
	}

	return instance;
}

NS_END
