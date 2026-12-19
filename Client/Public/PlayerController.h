#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

//local 입력을 gameplay command로 바꾸는 client 입력 경계
//level, character, networkmanager 사이에서 다음 흐름만 조정
//우클릭 -> 월드 목표 계산 -> Send_MoveGoal
NS_BEGIN(Client)
class CCharacter;
class IPlayerCommandSink;
class CSkillGroundTargetPreview;
class CClickMoveEffect;
struct CHARACTER_SPEC;

/* 이동·스킬 명령은 다음 서버 동작 경계에서 제어를 넘겨받는다.
	이미 누른 마우스 왼쪽 버튼이 기본 공격을 즉시 재전송해 제어를 다시
	가져가지 않도록 실제로 뗄 때까지 막는다. DirectInput과
	독립된 상태라 헤드리스 검사에서도 입력 경계를 확인할 수 있다. */
class CBASIC_ATTACK_RESEND_GATE final
{
public:
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Set_LocalCharacter
	// m_suppressUntilRelease를 false로 되돌린다.
	constexpr void Reset()
	{
		m_suppressUntilRelease = false;
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// true 값을 m_suppressUntilRelease에 기록한다.
	constexpr void Suppress_UntilRelease()
	{
		m_suppressUntilRelease = true;
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Poll_BasicAttack (반환값을 resendSuppressed에 저장)
	constexpr bool_t Observe_Button(const bool_t isDown)
	{
		// 판단 1. 보내기를 막아 둔 버튼은 실제로 뗀 뒤에 다시 누를 수 있다. 매 프레임 같은 누름을 새 공격으로 보내지 않도록 해제 시점까지 상태를 기억한다.
		if (!isDown)
		{
			m_suppressUntilRelease = false;
		}
		return isDown && m_suppressUntilRelease;
	}

private:
	bool_t m_suppressUntilRelease = false;
};

/* Ctrl을 한 번 누르면 실제 왼쪽 클릭 한 번만 허용한다. UI 점유·포커스
	상실 중에도 물리 입력 경계를 기록하고 소비한 클릭은 버튼을 뗄 때까지 점유한다. */
class CPING_INPUT_GATE final
{
public:
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Set_LocalCharacter
	// Ctrl·왼쪽 버튼의 직전 상태와 핑 입력 대기·버튼 점유를 함께 초기화해 이전 입력이 다음 프레임의 새 조합에 섞이지 않게 한다.
	constexpr void Reset()
	{
		*this = {};
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update (반환값을 pingRequested에 저장)
	// ctrl 값을 m_wasCtrl에 기록한다.
	constexpr bool_t Observe(bool_t ctrl, bool_t left, bool_t otherCommand, bool_t enabled)
	{
		// 판단 1. Ctrl과 왼쪽 버튼은 누른 첫 프레임만 이벤트가 된다. 도구가 입력을 가져간 동안에도 물리 상태를 기록해야 복귀 직후 눌린 키가 새 입력으로 보이지 않는다.
		const bool_t ctrlPressed = ctrl && !m_wasCtrl;
		const bool_t leftPressed = left && !m_wasLeft;
		m_wasCtrl = ctrl;
		m_wasLeft = left;
		if (!left)
		{
			m_ownsLeft = false;
		}
		// 판단 2. 핑은 Ctrl을 새로 누르면 한 번 대기한다. Ctrl을 떼거나 입력 권한을 잃으면 대기를 취소한다.
		if (!enabled || !ctrl)
		{
			m_pending = false;
		}
		else if (ctrlPressed)
		{
			m_pending = true;
		}
		// 판단 2-1. 다른 명령이 같은 조합을 사용했으면 해당 클릭을 핑으로도 보내지 않는다.
		if (otherCommand)
		{
			m_pending = false;
		}
		const bool_t fire = enabled && m_pending && leftPressed;
		// 판단 3. 핑을 보낸 클릭은 버튼을 놓을 때까지 점유한다. 누른 채 유지한 다음 프레임에서 일반 클릭으로 재사용하는 것을 막는다.
		if (fire)
		{
			m_pending = false;
			m_ownsLeft = true;
		}
		return fire;
	}
	// 현재 m_pending 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	constexpr bool_t Is_Pending() const
	{
		return m_pending;
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// 현재 m_ownsLeft 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	constexpr bool_t Owns_LeftPress() const
	{
		return m_ownsLeft;
	}

private:
	bool_t m_wasCtrl = false;
	bool_t m_wasLeft = false;
	bool_t m_pending = false;
	bool_t m_ownsLeft = false;
};

/* 서버의 잡기·패턴 구속은 현재 눌린 모든 입력을 소비한다.
	구속이 끝나면 이전에 놓은 다른 키는 즉시 쓸 수 있다.
	잡히기 전부터 누른 입력이 자동 이동·스킬 해제·에스더·기본
	공격 재전송으로 이어지지는 않는다. */
class CPLAYER_CAPTURE_INPUT_GATE final
{
public:
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Set_LocalCharacter
	// UI가 포착해 놓인 입력의 차단 플래그를 모든 슬롯에서 해제해 새 입력 상태로 시작한다.
	constexpr void Reset()
	{
		m_blocked.fill(false);
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update (input에 CPLAYER_CAPTURE_INPUT_GATE::LEFT_MOUSE 전달)
	// 버튼이 실제로 눌린 동안 UI가 포착한 입력 슬롯은 차단 상태로 표시한다.
	constexpr void Observe(const size_t input, const bool_t physicallyDown, const bool_t captured)
	{
		// 판단 1. 해당 버튼을 물리적으로 놓았을 때 차단을 해제한다.
		if (!physicallyDown)
		{
			m_blocked[input] = false;
		}
		else if (captured)
		{
			m_blocked[input] = true;
		}
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update (input에 CPLAYER_CAPTURE_INPUT_GATE::LEFT_MOUSE 전달)
	// input를 인덱스로 사용해 m_blocked의 해당 항목을 반환한다.
	constexpr bool_t Is_Blocked(const size_t input) const
	{
		return m_blocked[input];
	}
	static constexpr size_t LEFT_MOUSE = 256u;
	static constexpr size_t RIGHT_MOUSE = 257u;

private:
	array<bool_t, 258> m_blocked{};
};

/* Update 밖에서 호출되는 플레이어 명령도 같은 구속 상태 검사를 거친다.
	아래 계약 검사는 가짜 명령 수신기의 호출 수로 이를 확인한다. */
// 호출 위치 · PlayerInputGateContract::Validate_CapturedPublicCommandSuppression
template <typename TRequest>
constexpr bool_t Try_SubmitUncapturedPlayerCommand(const bool_t captured, const TRequest& request)
{
	return !captured && request();
}

/* 짧게 클릭하면 첫 명령만 전송한다.
	계속 누르면 일반 클릭 시간만큼 기다린
	뒤 콤보 허용 구간보다 짧은 고정
	간격으로 기본 공격을 재요청한다. 구간의
	시작은 서버만 알므로 클라이언트에서 예측하지
	않는다.

	UI가 점유한 채 시작했거나 도중에 차단된
	누름은 실제 버튼을 떼기 전까지 공격에
	쓰지 않는다. 유효한 누름은 명령
	수신기가 수락한 뒤에만 소비해 일시적 전송
	실패 시 재시도할 수 있다. */
class CBASIC_ATTACK_PRESS_EDGE_GATE final
{
public:
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Set_LocalCharacter
	// m_LastSubmittedAt를 {}로 되돌린다.
	constexpr void Reset()
	{
		m_isCurrentPressActive = false;
		m_isCurrentPressConsumed = false;
		m_isCurrentPressBlocked = false;
		m_hasSubmittedAutoRepeat = false;
		m_LastSubmittedAt = {};
	}

	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	constexpr bool_t Should_Submit(
		const bool_t isPhysicallyDown, const bool_t isCommandEligible, const std::chrono::steady_clock::time_point now)
	{
		if (!isPhysicallyDown)
		{
			Reset();
			return false;
		}

		if (!m_isCurrentPressActive)
		{
			m_isCurrentPressActive = true;
			m_isCurrentPressBlocked = !isCommandEligible;
			m_isCurrentPressConsumed = m_isCurrentPressBlocked;
		}
		else if (!isCommandEligible)
		{
			m_isCurrentPressBlocked = true;
			m_isCurrentPressConsumed = true;
		}

		if (!isCommandEligible || m_isCurrentPressBlocked)
		{
			return false;
		}
		// 판단 1. m_isCurrentPressConsumed 조건이 꺼진 경우 true를 반환한다. true 값을 m_hasSubmittedAutoRepeat에 기록한다.
		if (!m_isCurrentPressConsumed)
		{
			return true;
		}

		const std::chrono::milliseconds interval = m_hasSubmittedAutoRepeat ? REPEAT_INTERVAL : INITIAL_HOLD_DELAY;
		if (now - m_LastSubmittedAt < interval)
		{
			return false;
		}

		m_hasSubmittedAutoRepeat = true;
		m_isCurrentPressConsumed = false;
		return true;
	}

	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	constexpr void Commit_Submission(const std::chrono::steady_clock::time_point now)
	{
		// 판단 1. m_isCurrentPressActive 조건이 꺼진 경우 이 단계에서 반환한다. now 값을 m_LastSubmittedAt에 기록한다.
		if (!m_isCurrentPressActive)
		{
			return;
		}
		m_isCurrentPressConsumed = true;
		m_LastSubmittedAt = now;
	}
	static constexpr std::chrono::milliseconds INITIAL_HOLD_DELAY{180};
	static constexpr std::chrono::milliseconds REPEAT_INTERVAL{100};

private:
	bool_t m_isCurrentPressActive = false;
	bool_t m_isCurrentPressConsumed = false;
	bool_t m_isCurrentPressBlocked = false;
	bool_t m_hasSubmittedAutoRepeat = false;
	std::chrono::steady_clock::time_point m_LastSubmittedAt{};
};

/* 요청 콜백은 아래 컴파일 시점 검사에서 가짜 수신기를 연결하고 런타임에서는
	CPlayerController의 실제 명령 제출을 연결한다.
	지점 지정 시전이 실제로 승인되어야 기본 공격 입력을 억제한다. */
// 호출 위치 · PlayerInputGateContract::Validate_GroundTargetConfirmTransaction
template <typename TRequest>
constexpr bool_t Try_Commit_GroundTargetConfirmation(
	CBASIC_ATTACK_RESEND_GATE& basicAttackGate, const TRequest& request)
{
	if (!request())
	{
		return false;
	}
	basicAttackGate.Suppress_UntilRelease();
	return true;
}

NS_BEGIN(PlayerInputGateContract)
constexpr bool_t Validate_CapturePhysicalReleaseRearm()
{
	// 판단 1. 입력 캡처 뒤 물리 키를 해제해야 해당 입력이 다시 허용되는지 여러 입력 번호로 확인한다.
	CPLAYER_CAPTURE_INPUT_GATE gate;
	for (size_t input : {size_t{16u}, CPLAYER_CAPTURE_INPUT_GATE::LEFT_MOUSE, CPLAYER_CAPTURE_INPUT_GATE::RIGHT_MOUSE})
	{
		gate.Observe(input, true, true);
		gate.Observe(input, true, false);
		if (!gate.Is_Blocked(input))
		{
			return false;
		}
		gate.Observe(input, false, false);
		gate.Observe(input, true, false);
		if (gate.Is_Blocked(input))
		{
			return false;
		}
	}
	return !gate.Is_Blocked(17u);
}
static_assert(Validate_CapturePhysicalReleaseRearm(), "captured input must remain blocked until physical release");
// 입력 캡처 중 공개 명령의 실제 제출 횟수를 세어 차단 여부와 요청 반환값을 검증한다.
constexpr bool_t Validate_CapturedPublicCommandSuppression()
{
	uint32_t submitted = 0u;
	const auto request = [&submitted]()
	{
		++submitted;
		return true;
	};
	if (Try_SubmitUncapturedPlayerCommand(true, request) || Try_SubmitUncapturedPlayerCommand(true, request) ||
		submitted != 0u)
	{
		return false;
	}
	// 판단 1. Try_SubmitUncapturedPlayerCommand도 false를 사용하므로 먼저 Try_SubmitUncapturedPlayerCommand의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_SubmitUncapturedPlayerCommand(false, request) || submitted != 1u)
	{
		return false;
	}
	return !Try_SubmitUncapturedPlayerCommand(
		false,
		[]()
		{
			return false;
		});
}
static_assert(
	Validate_CapturedPublicCommandSuppression(), "captured public player commands must not call the command sink");
// PlayerInputGateContract::Validate_GroundTargetConfirmTransaction에서 참조하는 자료형이다.
struct CONFIRM_REQUEST_STUB final
{
	// 확인 요청 검증에서 미리 정한 accepted 값을 돌려주어 승인·거절 응답을 각각 재현한다.
	constexpr bool_t operator()() const
	{
		return accepted;
	}
	bool_t accepted = false;
};

constexpr bool_t Validate_BasicAttackPressTransitions()
{
	using GATE = CBASIC_ATTACK_PRESS_EDGE_GATE;
	constexpr std::chrono::steady_clock::time_point START{};
	constexpr std::chrono::milliseconds ONE_FRAME_SHORT{1};
	CBASIC_ATTACK_PRESS_EDGE_GATE gate{};

	/* UI나 입력 점유자가 소비한 누름은 누른 시간이 길어도 실제 버튼을 뗄
			때까지 차단한다. */
	if (gate.Should_Submit(true, false, START) || gate.Should_Submit(true, true, START + GATE::INITIAL_HOLD_DELAY) ||
		gate.Should_Submit(false, false, START))
	{
		return false;
	}

	/* 명령 제출이 실패하면 누름을 소비하지 않아 버튼을 누른 채로 재시도할 수 있다. */
	if (!gate.Should_Submit(true, true, START) || !gate.Should_Submit(true, true, START))
	{
		return false;
	}

	/* 첫 명령을 수락하면 클릭으로 간주하는 시간이 지날 때까지 같은 누름을 추가 명령에 쓰지 않는다. */
	gate.Commit_Submission(START);
	if (gate.Should_Submit(true, true, START) ||
		gate.Should_Submit(true, true, START + GATE::INITIAL_HOLD_DELAY - ONE_FRAME_SHORT))
	{
		return false;
	}

	/* 버튼을 계속 누르면 이어지는 콤보 입력을 자동으로 제출한다. */
	constexpr std::chrono::steady_clock::time_point FIRST_REPEAT = START + GATE::INITIAL_HOLD_DELAY;
	// 판단 1. 같은 버튼을 계속 누르는 경우에는 첫 입력과 반복 허용 시점이 다르다. 반복 경계에 도달한 첫 프레임의 제출 결과를 검사한다.
	if (!gate.Should_Submit(true, true, FIRST_REPEAT))
	{
		return false;
	}
	gate.Commit_Submission(FIRST_REPEAT);

	/* 첫 연속 입력 뒤에는 더 짧은 간격으로 다음 입력을 반복한다. */
	if (gate.Should_Submit(true, true, FIRST_REPEAT + GATE::REPEAT_INTERVAL - ONE_FRAME_SHORT))
	{
		return false;
	}
	if (!gate.Should_Submit(true, true, FIRST_REPEAT + GATE::REPEAT_INTERVAL))
	{
		return false;
	}

	/* 처음에 유효했던 누름도 한 프레임 차단되면 실제로 뗄 때까지 차단 상태가 그 누름을
			소유한다. */
	gate.Commit_Submission(FIRST_REPEAT + GATE::REPEAT_INTERVAL);
	if (gate.Should_Submit(true, false, FIRST_REPEAT + GATE::REPEAT_INTERVAL) ||
		gate.Should_Submit(true, true, FIRST_REPEAT + GATE::REPEAT_INTERVAL + GATE::INITIAL_HOLD_DELAY))
	{
		return false;
	}

	/* 버튼을 떼면 다음 누름에서 첫 명령을 즉시 보낼 수 있다. */
	if (gate.Should_Submit(false, false, START) || !gate.Should_Submit(true, true, START))
	{
		return false;
	}
	return true;
}

constexpr bool_t Validate_GroundTargetConfirmTransaction()
{
	CBASIC_ATTACK_RESEND_GATE gate{};
	if (gate.Observe_Button(true))
	{
		return false;
	}

	/* 지점 지정이 거절되면 기본 공격을 계속 사용할 수 있다. 수락되면 버튼을 뗄 때까지 왼쪽 클릭을 점유한다. */
	// 판단 1. 지면 확정이 거절된 경우와 성공한 경우를 따로 실행한다. 거절된 클릭 때문에 다음 유효 입력까지 소비되지 않는지 확인한다.
	if (Try_Commit_GroundTargetConfirmation(gate, CONFIRM_REQUEST_STUB{false}) || gate.Observe_Button(true))
	{
		return false;
	}
	if (!Try_Commit_GroundTargetConfirmation(gate, CONFIRM_REQUEST_STUB{true}) || !gate.Observe_Button(true))
	{
		return false;
	}
	return !gate.Observe_Button(false) && !gate.Observe_Button(true);
}

static_assert(Validate_BasicAttackPressTransitions(), "basic-attack press edge transaction regressed");
static_assert(Validate_GroundTargetConfirmTransaction(), "ground-target confirm LMB ownership regressed");
NS_END

enum class GROUND_TARGETING_KIND : uint8_t
{
	NONE,
	SKILL,
	ITEM
};

enum class GROUND_TARGETING_CLICK : uint8_t
{
	NONE,
	CANCEL,
	CONFIRM
};
/* 필터가 버튼을 가린 동안에도 물리적 누름·해제를 기록한다. 차단된
	   누름은 한 번 뗀 뒤에야 확정에 쓸 수 있고, 동시 클릭이면 취소를 우선한다. */
// 호출 위치 · PlayerController.cpp의 CPlayerController::Update (반환값을 click에 저장)
inline GROUND_TARGETING_CLICK Poll_GroundTargetingClick(
	bool_t confirmDown,
	bool_t cancelDown,
	bool_t confirmAllowed,
	bool_t cancelAllowed,
	bool_t& wasConfirmDown,
	bool_t& wasCancelDown)
{
	const bool_t cancelEdge = cancelAllowed && cancelDown && !wasCancelDown;
	const bool_t confirmEdge = confirmAllowed && confirmDown && !wasConfirmDown;
	wasConfirmDown = confirmDown;
	wasCancelDown = cancelDown;
	return cancelEdge    ? GROUND_TARGETING_CLICK::CANCEL
		   : confirmEdge ? GROUND_TARGETING_CLICK::CONFIRM
						 : GROUND_TARGETING_CLICK::NONE;
}

/* 두 단계 지점 지정 스킬·아이템 입력의 상태 규칙이다.
	 DirectInput·통신·내비게이션·렌더링과 분리해 Client를
	 열지 않고 범위 제한·취소·확정을 검사할 수 있다. */
class CGROUND_TARGETING_STATE final
{
public:
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// skillId 값을 m_iSkillId에 기록한다.
	bool_t Begin(LostArk::Shared::SKILL_ID skillId, f32_t maximumRange)
	{
		// 판단 1. maximumRange가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (LostArk::Shared::INVALID_SKILL_ID == skillId || !std::isfinite(maximumRange) || maximumRange <= 0.f)
		{
			return false;
		}
		m_eKind = GROUND_TARGETING_KIND::SKILL;
		m_strItemId.clear();
		m_iItemRequestSequence = 0u;
		m_iSkillId = skillId;
		m_fMaximumRange = maximumRange;
		m_TargetPosition = {};
		m_hasCursor = false;
		m_hasTargetSample = false;
		m_isActive = true;
		return true;
	}

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_UseItem (maximumRange에 item->fTargetRangeM 전달)
	// itemId 값을 m_strItemId에 기록한다.
	bool_t Begin_Item(const string& itemId, uint32_t requestSequence, f32_t maximumRange)
	{
		// 판단 1. maximumRange가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (itemId.empty() || 0u == requestSequence || !std::isfinite(maximumRange) || maximumRange <= 0.f)
		{
			return false;
		}
		m_eKind = GROUND_TARGETING_KIND::ITEM;
		m_iSkillId = LostArk::Shared::INVALID_SKILL_ID;
		m_strItemId = itemId;
		m_iItemRequestSequence = requestSequence;
		m_fMaximumRange = maximumRange;
		m_TargetPosition = {};
		m_hasCursor = false;
		m_hasTargetSample = false;
		m_isActive = true;
		return true;
	}

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Cancel_GroundTargeting
	// 진행 중인 지면 지정 스킬의 조준 상태를 초기값으로 돌려 현재 선택과 커서 추적을 취소한다.
	void Cancel()
	{
		*this = {};
	}

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// true 값을 m_hasCursor에 기록한다.
	bool_t Update_Cursor(const float3_t& casterPosition, const float3_t& rawCursorPosition)
	{
		// 판단 1. casterPosition.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!m_isActive || !std::isfinite(casterPosition.x) || !std::isfinite(casterPosition.y) ||
			!std::isfinite(casterPosition.z) || !std::isfinite(rawCursorPosition.x) ||
			!std::isfinite(rawCursorPosition.z))
		{
			if (m_isActive)
			{
				m_hasCursor = false;
				m_hasTargetSample = false;
			}
			return false;
		}
		float deltaX = rawCursorPosition.x - casterPosition.x;
		float deltaZ = rawCursorPosition.z - casterPosition.z;
		const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;
		const float rangeSquared = m_fMaximumRange * m_fMaximumRange;
		if (distanceSquared > rangeSquared && distanceSquared > 0.f)
		{
			const float scale = m_fMaximumRange / std::sqrt(distanceSquared);
			deltaX *= scale;
			deltaZ *= scale;
		}
		m_TargetPosition = {casterPosition.x + deltaX, casterPosition.y, casterPosition.z + deltaZ};
		m_hasCursor = true;
		m_hasTargetSample = false;
		return true;
	}

	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// sampledPosition 값을 m_TargetPosition에 기록한다.
	bool_t Apply_TargetSample(const float3_t& sampledPosition)
	{
		// 판단 1. sampledPosition.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!m_isActive || !m_hasCursor || !std::isfinite(sampledPosition.x) || !std::isfinite(sampledPosition.y) ||
			!std::isfinite(sampledPosition.z) || std::abs(sampledPosition.x - m_TargetPosition.x) > 0.001f ||
			std::abs(sampledPosition.z - m_TargetPosition.z) > 0.001f)
		{
			m_hasTargetSample = false;
			return false;
		}
		m_TargetPosition = sampledPosition;
		m_hasTargetSample = true;
		return true;
	}

	// 스킬 호출부는 먼저 내비게이션이 유효한지 확인한다. 아이템 호출부는 사용 의도만 준비한다.
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// Apply_TargetSample에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Apply_WalkableSample(const float3_t& sampledPosition)
	{
		return Apply_TargetSample(sampledPosition);
	}

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// m_hasTargetSample를 false로 되돌린다.
	void Invalidate_Cursor(const float3_t& casterPosition)
	{
		if (!m_isActive)
		{
			return;
		}
		m_TargetPosition = casterPosition;
		m_hasCursor = false;
		m_hasTargetSample = false;
	}

	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// 현재 m_isActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Active() const
	{
		return m_isActive;
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// m_eKind가 GROUND_TARGETING_KIND::ITEM 상태인지 확인한다.
	bool_t Is_Item() const
	{
		return GROUND_TARGETING_KIND::ITEM == m_eKind;
	}
	// 이 객체에 저장된 m_eKind 값을 반환한다.
	GROUND_TARGETING_KIND Get_Kind() const
	{
		return m_eKind;
	}
	// 소유 객체의 m_strItemId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CPlayerController::Update(PlayerController.cpp)
	const string& Get_ItemId() const
	{
		return m_strItemId;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update 내부 람다
	// 이 객체에 저장된 m_iItemRequestSequence 값을 반환한다.
	uint32_t Get_ItemRequestSequence() const
	{
		return m_iItemRequestSequence;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// m_isActive, m_hasCursor, m_hasTargetSample가 참일 때만 true다.
	bool_t Can_Confirm() const
	{
		return m_isActive && m_hasCursor && m_hasTargetSample;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// 이 객체에 저장된 m_iSkillId 값을 반환한다.
	LostArk::Shared::SKILL_ID Get_SkillId() const
	{
		return m_iSkillId;
	}
	// 이 객체에 저장된 m_fMaximumRange 값을 반환한다.
	f32_t Get_MaximumRange() const
	{
		return m_fMaximumRange;
	}
	// 소유 객체의 m_TargetPosition에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CPlayerController::Update(PlayerController.cpp)
	const float3_t& Get_TargetPosition() const
	{
		return m_TargetPosition;
	}

private:
	GROUND_TARGETING_KIND m_eKind = GROUND_TARGETING_KIND::NONE;
	string m_strItemId;
	uint32_t m_iItemRequestSequence = 0u;
	LostArk::Shared::SKILL_ID m_iSkillId = LostArk::Shared::INVALID_SKILL_ID;
	f32_t m_fMaximumRange = 0.f;
	float3_t m_TargetPosition{};
	bool_t m_hasCursor = false;
	bool_t m_hasTargetSample = false;
	bool_t m_isActive = false;
};

class CPlayerController final
{
public:
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Commit_ServerArena
	void Set_LocalCharacter(const shared_ptr<CCharacter>& character);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_LocalCharacter
	void Rebind_LocalCharacter(const shared_ptr<CCharacter>& character);
	// 현재 레벨이 연결한 수신자를 UI 명령을 제출하는 동안만 차용한다.
	// 호출 위치 · PlayerUIInput.cpp의 Find_InventoryCommandSink
	IPlayerCommandSink* Get_CommandSink() const
	{
		return m_pCommandSink.get();
	}
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	void Set_CommandSink(const shared_ptr<IPlayerCommandSink>& commandSink);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	bool_t Initialize_TargetingPreview(uint32_t levelIndex);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	bool_t Initialize_ClickMoveEffect(uint32_t levelIndex);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Ready_ServerGameplay
	// allow 값을 m_allowCapturedKeyboardInput에 보관한다.
	void Set_AllowCapturedKeyboardInput(bool_t allow);

	/* 사망 화면의 부활 버튼이 직접 요청한다. Update에서
		매 프레임 입력을 찾을 필요가 없다. */
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_DeadScene
	bool_t Request_Revive();
	/* 탈것 창의 탑승·하차 버튼은 H 키와 같은 서버 요청·대기 순번을 사용한다.
		vehicleId 0이면 하차다. 대기 중인 요청이 있거나 현재 플레이어가
		탈 수 없으면 false다. */
	// 대표 호출 위치 · VehicleDebugPanel.cpp의 CVehicleDebugPanel::Render
	bool_t Request_VehicleRiding(uint32_t vehicleId);
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Request_UseItem
	bool_t Request_UseItem(uint32_t requestSequence, const string& itemId);
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools (itemId에 selectedItem.strItemId 전달)
	bool_t Request_DebugGiveItem(uint32_t requestSequence, const string& itemId, uint32_t quantity);
	// 활성 레벨은 CPU에서 조회 가능한 맵 표면을 제공한다. Controller는 입력과 타입이 지정된 요청을 소유한다.
	using MOVEMENT_SURFACE_RESOLVER = function<bool_t(const float3_t&, const float3_t&, float3_t&)>;
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	// resolver의 내용을 m_MovementSurfaceResolver로 이동해 보관한다.
	void Set_MovementSurfaceResolver(MOVEMENT_SURFACE_RESOLVER resolver);
	using ITEM_TARGET_RESOLVER = function<LostArk::Shared::NET_ENTITY_ID(const float3_t&, const float3_t&)>;
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	// resolver의 내용을 m_ItemTargetResolver로 이동해 보관한다.
	void Set_ItemTargetResolver(ITEM_TARGET_RESOLVER resolver);
	/* 칭호 창에서 적용·해제를 요청한다. titleId 0이면 해제다. 요청 대기
		중이거나 살아 있는 로컬 플레이어가 없으면 false다. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	bool_t Request_HonorTitle(uint32_t titleId);
	/* 월드맵 스퀘어홀 클릭의 holeId는 구역 문서에서 1부터 시작하는 행
		번호다. 서버가 플레이어 스냅샷의 SQUAREHOLE_SONG 동작으로 응답하므로
		대기 순번을 따로 두지 않는다. 플레이어가 바쁘거나 없으면 false다. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	bool_t Request_UseSquareHole(uint16_t holeId, bool_t finishedColosseumReturn = false);
	/* F1에서 H 키로 탑승할 탈것을 고른다. 0이거나 현재 직업의
		탑승 자세가 없는 탈것이면 해당 자세가 있는 첫 카탈로그 탈것을 사용한다. */
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update_Rows (vehicleId에 Row.iVehicleId 전달)
	static void Set_PreferredVehicleId(uint32_t vehicleId)
	{
		s_iPreferredVehicleId = vehicleId;
	}
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools (반환값을 preferredVehicleId에 저장)
	// s_iPreferredVehicleId에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	static uint32_t Get_PreferredVehicleId()
	{
		return s_iPreferredVehicleId;
	}
#ifdef _DEBUG
	// O 키 디버그 사망 요청은 PACKET_TYPE::C2S_DEBUG_KILL_SELF를 사용한다.
	bool_t Request_DebugKillSelf();
#endif

	// 레벨은 카메라·모달·레이드 단계에서 허용한 입력을 넘긴다. 둘 다 꺼도 누름/해제와 서버 회신은 갱신한다.
	// PlayerController.cpp의 CPlayerController::Update의 매개변수 형식으로 쓰인다.
	struct FRAME_PERMISSIONS
	{
		bool_t gameplayCommands = false;
		bool_t debugPlacement = false;
	};
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	// permissions의 debugPlacement·gameplayCommands 값을 입력으로 사용한다.
	void Update(FRAME_PERMISSIONS permissions);
#ifdef _DEBUG
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	bool_t Begin_DebugPlayerPlacement(LostArk::Shared::WORLD_ID worldId);
#endif
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	void Cancel_DebugPlayerPlacement();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_RetireGateActivation
	void Retire_DebugPlayerPlacementRequest(const string& reason);
	/* F1 관문 버튼은 지면을 피킹하지 않고 고정 아레나 좌표를 제출한다.
		Move Player와 같은 서버 검증·요청 순번·응답 경로를 사용한다. */
	// 대표 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute
	bool_t Request_DebugTeleportToPosition(LostArk::Shared::WORLD_ID worldId, f32_t x, f32_t y, f32_t z);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_ReturnToStart
	bool_t Request_DebugReturnToKoukuStart();
	// Action Workbench의 방 참가자 배치는 두 빌드 모두 typed Server 검증을 거친다.
	// 호출 위치 · SequencePlaybackSession.cpp의 CSequencePlaybackSession::Sample_Arrivals
	bool_t Request_KoukuRoomPlayerArrival(
		uint32_t requestSequence,
		uint32_t runEpoch,
		const string& rootPatternId,
		const string& occurrenceId,
		uint32_t playerSlot,
		f32_t x,
		f32_t y,
		f32_t z,
		string& outStatus);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Can_DebugEntranceReplay
	// 현재 m_debugPlacementArmed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_DebugPlayerPlacementArmed() const
	{
		return m_debugPlacementArmed;
	}
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Can_DebugEntranceReplay
	// 0u 값이 m_pendingDebugPlacementSequence와 다른지 확인한다.
	bool_t Is_DebugPlayerPlacementPending() const
	{
		return 0u != m_pendingDebugPlacementSequence;
	}
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateCommandResults
	// 현재 m_debugPlacementSucceeded 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Did_DebugPlayerPlacementSucceed() const
	{
		return m_debugPlacementSucceeded;
	}
	// 소유 객체의 m_debugPlacementStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_ArenaCameraAndPlayerControls(LevelNavigationPanel.cpp)
	const string& Get_DebugPlayerPlacementStatus() const
	{
		return m_debugPlacementStatus;
	}
	/* F1의 광대 변신·플레이어 복귀 버튼은 이 플레이어의
		광기 형태를 서버에 요청한다. 스냅샷이 몸체를 교체하고
		타입별 응답은 결과만 보고한다. */
	// 대표 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls (mode에 LostArk::Shared::KOUKU_HUD_MODE::DANCE 전달)
	bool_t Request_DebugKoukuHudMode(LostArk::Shared::KOUKU_HUD_MODE mode);
#ifdef _DEBUG
	/* 디버그 빙고판 채우기를 요청한다. 변경된 보드는 월드 스냅샷으로 복제된다. */
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	bool_t Request_DebugBingoFill(uint32_t cellMask, bool_t reset);
	/* 디버그 빙고 폭탄을 요청하면 서버가 이 세션의 플레이어에게 표식을 준다. */
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	bool_t Request_DebugBingoBomb();
	/* 디버그 빙고 망치의 위치는 20개 기준점 중 서버가 고른다. */
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	bool_t Request_DebugBingoHammer();
	/* F1의 "Normal Monster 1/2"는 서버에 연결된 웨이브 그룹의 재소환을 요청한다. */
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_WaveMonsterButtons (button에 button.eButton 전달)
	bool_t Request_DebugResummonWaveMonsters(LostArk::Shared::WAVE_MONSTER_BUTTON button);
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	bool_t Request_DebugMadnessForm(LostArk::Shared::PLAYER_MADNESS_FORM form);
	/* F1에서 에스더를 이름으로 골라 로컬 캐릭터 앞쪽 몇 미터를
		조준한다. 시전은 서버가 결정하며 게이지 값은 바꾸지 않는다. */
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools 내부 람다
	bool_t Request_DebugUseEsther(LostArk::Shared::ESTHER_ID esther);
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugMadnessForm
	// 0u 값이 m_pendingDebugMadnessFormSequence와 다른지 확인한다.
	bool_t Is_DebugMadnessFormPending() const
	{
		return 0u != m_pendingDebugMadnessFormSequence;
	}
	// 소유 객체의 m_debugMadnessFormStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
	const string& Get_DebugMadnessFormStatus() const
	{
		return m_debugMadnessFormStatus;
	}
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	// enabled 값을 m_debugMarioJumpEnabled에 보관한다.
	void Set_DebugMarioJumpEnabled(bool_t enabled)
	{
		m_debugMarioJumpEnabled = enabled;
	}
	// 소유 객체의 m_debugMarioJumpStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
	const string& Get_DebugMarioJumpStatus() const
	{
		return m_debugMarioJumpStatus;
	}
	// 소유 객체의 m_MarioReturnStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
	const string& Get_MarioReturnStatus() const
	{
		return m_MarioReturnStatus;
	}
#endif

	/* 다음 Update에서 이동 클릭이
		있었는지와 상관없이 한 번 소비하고
		해제한다. CPartyInteractionView가
		플레이어 우클릭을
		찾으면 Update 전에 호출해
		파티 메뉴를 연 같은 클릭이 이동
		명령으로도 나가지 않게 한다. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ShipNpcInteraction
	void Suppress_MoveClickThisFrame();

	/* 커서를 월드 광선으로 역투영한 뒤 groundY 평면과
		교차시킨다. 필요한 커서·뷰포트·뷰·투영 행렬을
		CGameInstance에서 읽어 멤버 상태를 쓰지 않으므로
		정적 함수로 공유한다. Level_Bern도 고정
		NPC 우클릭 검사에 이 계산을 재사용한다. */
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update (groundY에 caster.y 전달)
	static bool_t Try_PickGroundPlane(f32_t groundY, float3_t& outPosition);

	/* 커서의 월드 광선을 따로 제공한다.
		Try_PickGroundPlane은 이를
		수평 지면과 교차시키지만
		CPartyInteractionView 등은 캐릭터·NPC의
		실제 위치에 광선을 검사할 수 있다. */
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PickExistingModel
	static bool_t Try_PickWorldRay(vector_t& outOrigin, vector_t& outDirection);

	/* 클릭 이동과 같은 순번·재전송 제어·클릭
		효과 경로로 호출부가 계산한 목적지를 보낸다.
		범위 밖 NPC를 우클릭해 접근하는
		경우가 해당한다. 누른 채 이동은 효과를 생략하고
		개별 NPC 클릭은 기본 피드백을 유지한다. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ShipNpcInteraction
	// Request_MoveToPointResolved에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Request_MoveToPoint(const float3_t& goal, bool_t playClickEffect = true);
	// 표현 방향의 기준만 제공한다. 마리오 입력 모드는 서버가 복제한 스테이지가 결정한다.

private:
	/* 일반 클릭은 깊이 검사로 찾은 정확한 표면 지점을 표현에
		   전달할 수 있다. 내비게이션 목적지만 가진 상호작용 호출부는
		   기존 공개 이동 요청을 사용한다. */
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update_MovePicking
	bool_t Request_MoveToPointResolved(
		const float3_t& goal, bool_t playClickEffect, const float3_t* pExactClickSurface);

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Update_MovePicking(
		bool_t enabled, bool_t mouseDown, bool_t freshPress, const shared_ptr<CCharacter>& character);
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update (반환값을 marioControlsActive에 저장)
	bool_t Update_MarioControls(bool_t gameplayCommandsEnabled);
	//실질적인 navigation picking을 통한 이동으로 교체
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_MovePicking
	bool_t Should_SendMoveGoal(
		bool_t wasRightMouseDown, f32_t characterX, f32_t characterZ, const float3_t& goal) const;

	/* 퀵슬롯을 한 번 순회해 현재 직업의 스킬이 연결되어 있고 이번에 새로
		누른 첫 슬롯을 고른다. outSkillId가 INVALID_SKILL_ID일
		때만 기록해 한 프레임에 스킬을 최대 하나 제출한다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Poll_SkillSlots(
		bool_t isKeyboardBlocked,
		bool_t useRawKeyboard,
		const shared_ptr<CCharacter>& character,
		LostArk::Shared::SKILL_ID& outSkillId,
		LostArk::Shared::SKILL_ID& outReleaseSkillId);

	/* 마우스 왼쪽 버튼은 키 코드가 아니므로 키보드 슬롯 검사 뒤에 확인한다.
		키보드가 스킬을 고르지 않았을 때만 채운다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Poll_SkillSlots
	void Poll_BasicAttack(
		CHARACTER_CLASS_ID characterClass,
		LostArk::Shared::PLAYER_STANCE_ID stance,
		LostArk::Shared::SKILL_ID& outSkillId,
		bool_t commandSuppressed);

	/* Ctrl+Z/X/C는 레이드 에스더 슬롯 1..3이다. 이번에 새로
		누른 키가 없으면 0이다. Ctrl 프레임은 일반 퀵슬롯 검사를 건너뛰어
		워로드의 일반 Z/X 스탠스 키에 영향을 주지 않는다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	uint8_t Poll_EstherSlot(bool_t isKeyboardBlocked, bool_t useRawKeyboard);
	/* 탑승 응답을 소비하고 H는 현재 상태에 따라 탑승·하차,
		탑승 중 R은 하차 요청으로 바꾼다. 직업의 탑승 자세가
		있는 첫 카탈로그 탈것을 사용한다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Update_VehicleRiding(bool_t inputAllowed, bool_t useRawKeyboard);
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Update_VehicleFlightInput(bool_t inputAllowed, bool_t useRawKeyboard);
	/* 탑승 중 Space/Q/W/E는 해당 슬롯의 탈것 스킬을 일반
		스킬 명령으로 제출한다. 시작 여부는 서버가 결정한다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Poll_VehicleSkillSlots(
		bool_t isKeyboardBlocked, bool_t useRawKeyboard, const shared_ptr<CCharacter>& character);
	/* 워터팡 아레나에서 서버가 물총 장착을 복제하면 Q/W/E/R은
		Shared 표에 있는 물총 공격을 일반 스킬 요청으로 제출한다.
		이동은 유지하고 발사 여부는 서버가 결정한다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Poll_WaterGunSlots(bool_t isKeyboardBlocked, bool_t useRawKeyboard, const shared_ptr<CCharacter>& character);
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update_VehicleRiding
	bool_t Send_VehicleRidingRequest(uint32_t vehicleId);
	/* 칭호 응답을 소비하고 서버 응답이 도착하지 않은 요청은 기한이 지나면 해제한다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Update_HonorTitle();
	/* G 키가 새로 눌린 프레임에만 true다. 실제 상호작용
		   제안이 있는지는 Update가 요청 전 확인한다. */
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	bool_t Poll_InteractKey(bool_t isKeyboardBlocked, bool_t useRawKeyboard);
	/* 일반 상태와 마리오가 G 입력을 응답으로 바꾸는 지점을
		   공유해 두 경로의 규칙이 달라지지 않게 한다. */
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Submit_InteractIfOffered(bool_t isKeyboardBlocked, bool_t useRawKeyboard);
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Cancel_GroundTargeting();
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Update_DebugPlayerPlacement();
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_MarioControls (반환값을 jumpSubmitted에 저장)
	bool_t Update_DebugMarioJump(bool_t gameplayCommandsEnabled);

private:
	// 포커스와 캐릭터 복원까지 확인한 이번 Update의 명령 권한이다. UI의 아이템 사용·F1 배치도 같은 값을 읽는다.
	enum class INPUT_AUTHORITY : uint8_t
	{
		OBSERVE_ONLY,
		GAMEPLAY,
		DEBUG_PLACEMENT
	};

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_MarioControls (반환값을 returnSubmitted에 저장)
	bool_t Update_MarioReturn(bool_t gameplayCommandsEnabled);
	INPUT_AUTHORITY m_eInputAuthority = INPUT_AUTHORITY::OBSERVE_ONLY;
	MOVEMENT_SURFACE_RESOLVER m_MovementSurfaceResolver;
	ITEM_TARGET_RESOLVER m_ItemTargetResolver;
	weak_ptr<CCharacter> m_pLocalCharacter;
	shared_ptr<IPlayerCommandSink> m_pCommandSink;
	int8_t m_iMarioFacing = 1;
	int8_t m_iLastMarioMoveDirection = 0;
	uint32_t m_iNextMarioMoveSequence = 1u;
	std::chrono::steady_clock::time_point m_MarioMoveSentAt{};
	bool_t m_wasMarioReturnDown = false;
	uint32_t m_nextMarioReturnSequence = 1u;
	uint32_t m_pendingMarioReturnSequence = 0u;
	std::chrono::steady_clock::time_point m_MarioReturnSentAt{};
	string m_MarioReturnStatus;

	bool_t m_wasInteractKeyDown = false;
	inline static uint32_t s_iPreferredVehicleId = 0u;
	bool_t m_wasVehicleKeyDown = false;
	bool_t m_wasVehicleDismountKeyDown = false;
	array<bool_t, 4> m_wasVehicleSkillKeyDown{};
	array<bool_t, 4> m_wasWaterGunKeyDown{};
	// 물총이 Q/W/E/R을 소유하는 동안 true다. 직업 퀵슬롯은 그 네 키를 건너뛴다.
	bool_t m_bWaterGunOwnsQuickSlots = false;
	std::chrono::steady_clock::time_point m_VehicleFlightInputSentAt{};
	float3_t m_LastVehicleFlightInput{};
	float3_t m_VehicleFlightDirection{};
	int m_iVehicleFlightAxes = 0;
	CPLAYER_CAPTURE_INPUT_GATE m_VehicleFlightInputGate;
	uint32_t m_nextVehicleRidingSequence = 1u;
	uint32_t m_pendingVehicleRidingSequence = 0u;
	std::chrono::steady_clock::time_point m_vehicleRidingSentAt{};
	uint32_t m_nextHonorTitleSequence = 1u;
	uint32_t m_nextSquareHoleSequence = 1u;
	uint32_t m_pendingHonorTitleSequence = 0u;
	std::chrono::steady_clock::time_point m_honorTitleSentAt{};
	uint32_t m_iNextMoveSequence = 1;
	uint32_t m_iNextActionSequence = 1;
	bool_t m_wasRightMouseDown = false;
	bool_t m_wasMazeLeftMouseDown = false;
	bool_t m_wasRightMousePhysicallyDown = false;
	bool_t m_isMoveClickSuppressed = false;
	std::chrono::steady_clock::time_point m_LastMoveGoalSentAt{};
	std::chrono::steady_clock::time_point m_LastMoveSurfaceQueryAt{};
	float3_t m_LastSentMoveGoal{};
	/* 누름·해제 기록은 슬롯 번호 대신 DirectInput 키
		코드로 색인한다. 누른 상태에서 슬롯 연결 스킬을 바꿔도
		새 입력으로 처리하지 않는다. */
	array<bool_t, 256> m_wasKeyDown{};
	LostArk::Shared::SKILL_ID m_iHeldSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint8_t m_byHeldKeyCode = 0;
	std::chrono::steady_clock::time_point m_LastSkillAimSentAt{};
	float3_t m_LastSentSkillAim{};
	/* 누르고 있는 기본 공격은 고정 간격으로 다시
		요청한다. 콤보 입력을 받는 구간은 서버가 결정하며
		클라이언트에 시작 시각을 알리지 않는다. */
	LostArk::Shared::SKILL_ID m_iHeldBasicAttackSkillId = LostArk::Shared::INVALID_SKILL_ID;
	CBASIC_ATTACK_PRESS_EDGE_GATE m_BasicAttackPressEdgeGate;
	CBASIC_ATTACK_RESEND_GATE m_BasicAttackResendGate;
	CPLAYER_CAPTURE_INPUT_GATE m_CaptureInputGate;
	CPING_INPUT_GATE m_PingInputGate;
	array<bool_t, 256> m_wasPingKeyDown{};
	bool_t m_allowCapturedKeyboardInput = false;
	/* 에스더 입력 경계는 m_wasKeyDown과 별도로 보관한다.
		일반 퀵슬롯이 Z/X를 매 프레임 기록하므로 일반 슬롯 검사를
		생략한 Ctrl 프레임이 새 누름으로 오인되지 않게 한다. */
	array<bool_t, 3> m_wasEstherKeyDown{};
	CGROUND_TARGETING_STATE m_GroundTargeting;
	CHARACTER_CLASS_ID m_eItemTargetingClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	uint32_t m_iItemTargetingLevel = 0xffffffffu;
	shared_ptr<CSkillGroundTargetPreview> m_pGroundTargetPreview;
	shared_ptr<CClickMoveEffect> m_pClickMoveEffect;
	bool_t m_wasTargetingLeftMouseDown = false;
	bool_t m_wasTargetingRightMouseDown = false;
	// 컨트롤러는 한 번의 피킹 요청과 그 응답의 연결만 소유한다. 플레이어 위치는 서버가 확정한다.
	bool_t m_debugPlacementArmed = false;
	bool_t m_wasDebugPlacementLeftDown = false;
	bool_t m_debugPlacementReplyDelayed = false;
	bool_t m_debugPlacementSucceeded = false;
	uint32_t m_nextDebugPlacementSequence = 1u;
	uint32_t m_pendingDebugPlacementSequence = 0u;
	LostArk::Shared::WORLD_ID m_debugPlacementWorld = LostArk::Shared::WORLD_ID::END;
	std::chrono::steady_clock::time_point m_debugPlacementSentAt{};
	string m_debugPlacementStatus;
#ifdef _DEBUG
	uint32_t m_nextDebugMadnessFormSequence = 1u;
	uint32_t m_pendingDebugMadnessFormSequence = 0u;
#endif
	string m_debugMadnessFormStatus;
	bool_t m_debugMarioJumpEnabled = false;
	bool_t m_wasDebugMarioUpDown = false;
	uint32_t m_nextDebugMarioJumpSequence = 1u;
	uint32_t m_pendingDebugMarioJumpSequence = 0u;
	std::chrono::steady_clock::time_point m_debugMarioJumpSentAt{};
	string m_debugMarioJumpStatus;
};
NS_END
