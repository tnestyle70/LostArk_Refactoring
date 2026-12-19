#pragma once
#include "Client_StdDefines.h"

NS_BEGIN(Client)

enum class CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE : uint8_t
{
	IDLE,
	PREWARM_PENDING,
	REQUEST_READY,
	REQUEST_SENT,
	PREWARM_FAILED_RETRYABLE,
	PREWARM_TIMED_OUT_RETRYABLE,
	REQUEST_FAILED_RETRYABLE,
	RESPONSE_TIMED_OUT_RETRYABLE
};

/* Keeps the on-demand Valtan presentation preparation separate from the
   authoritative spawn request.  REQUEST_READY may be consumed only once, so
   repeated frame probes cannot duplicate a Server command. */
class CCharacterSelectArenaSpawnGate final
{
public:
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Request_SelectedArenaSpawn (bRequiresPrewarm에 option.requiresValtanPrewarm 전달)
	// Is_Busy 검사를 통과한 경우 false를 반환한다.
	bool Begin(const bool bRequiresPrewarm)
	{
		if (Is_Busy())
		{
			return false;
		}
		m_eState = bRequiresPrewarm ? CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_PENDING
									: CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY;
		return true;
	}

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Advance_ArenaSpawnRequest
	// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_PENDING 값이 m_eState와 다른 경우 false를 반환한다. CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY 값을 m_eState에 기록한다.
	bool Mark_PrewarmReady()
	{
		// 판단 1. m_eState 갱신에 필요한 m_eState의 조건을 먼저 확인한다.
		// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_PENDING != m_eState인 경우에는 false를 반환한다.
		if (CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_PENDING != m_eState)
		{
			return false;
		}
		m_eState = CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY;
		return true;
	}

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Isolate_ValtanSpawnPreparationFailure
	// bTimedOut 입력으로 계산한 값을 m_eState에 저장해 다음 처리에서 사용한다.
	bool Mark_PrewarmFailed(const bool bTimedOut)
	{
		if (CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_PENDING != m_eState &&
			CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY != m_eState)
		{
			return false;
		}
		m_eState = bTimedOut ? CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_TIMED_OUT_RETRYABLE
							 : CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_FAILED_RETRYABLE;
		return true;
	}

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Advance_ArenaSpawnRequest
	// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY 값이 m_eState와 다른 경우 false를 반환한다. CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT 값을 m_eState에 기록한다.
	bool Try_ConsumeServerRequest()
	{
		// 판단 1. m_eState 갱신에 필요한 m_eState의 조건을 먼저 확인한다.
		// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY != m_eState인 경우에는 false를 반환한다.
		if (CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY != m_eState)
		{
			return false;
		}
		m_eState = CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT;
		return true;
	}

	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT 값이 m_eState와 다른 경우 false를 반환한다.
	bool Mark_RequestFailed()
	{
		// 판단 1. m_eState 갱신에 필요한 m_eState의 조건을 먼저 확인한다.
		// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT != m_eState인 경우에는 false를 반환한다.
		if (CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT != m_eState)
		{
			return false;
		}
		m_eState = CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_FAILED_RETRYABLE;
		return true;
	}

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT 값이 m_eState와 다른 경우 false를 반환한다.
	bool Mark_ResponseTimedOut()
	{
		// 판단 1. m_eState 갱신에 필요한 m_eState의 조건을 먼저 확인한다.
		// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT != m_eState인 경우에는 false를 반환한다.
		if (CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT != m_eState)
		{
			return false;
		}
		m_eState = CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::RESPONSE_TIMED_OUT_RETRYABLE;
		return true;
	}

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Reset_ArenaSpawnRequest
	// CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::IDLE 값을 m_eState에 기록한다.
	void Reset()
	{
		m_eState = CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::IDLE;
	}

	// 대표 호출 위치 · CCharacterSelectArenaSpawnGate::Is_Busy
	// m_eState가 CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_PENDING 상태인지 확인한다.
	bool Is_Preparing() const
	{
		return CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_PENDING == m_eState;
	}

	// 호출 위치 · CCharacterSelectArenaSpawnGate::Is_Busy
	// m_eState가 CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT 상태인지 확인한다.
	bool Is_RequestInFlight() const
	{
		return CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_SENT == m_eState;
	}

	// 대표 호출 위치 · CCharacterSelectArenaSpawnGate::Begin
	// Is_Preparing 검사를 통과한 경우 또는 CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY 값이 m_eState와 같은 경우 또는 Is_RequestInFlight 검사를 통과한 경우 true를 반환한다.
	bool Is_Busy() const
	{
		return Is_Preparing() || CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY == m_eState ||
			   Is_RequestInFlight();
	}

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionPanel
	bool Can_Retry() const
	{
		// 판단 1. 아레나 생성 게이트의 실패 상태 중 다시 준비·요청할 수 있는 상태인지 구분한다.
		switch (m_eState)
		{
		case CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_FAILED_RETRYABLE:
		case CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::PREWARM_TIMED_OUT_RETRYABLE:
		case CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_FAILED_RETRYABLE:
		case CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::RESPONSE_TIMED_OUT_RETRYABLE:
			return true;
		default:
			return false;
		}
	}

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Advance_ArenaSpawnRequest
	// 이 객체에 저장된 m_eState 값을 반환한다.
	CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE Get_State() const
	{
		return m_eState;
	}
	static constexpr std::chrono::seconds PREWARM_TIMEOUT{30};

private:
	CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE m_eState = CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::IDLE;
};

NS_END
