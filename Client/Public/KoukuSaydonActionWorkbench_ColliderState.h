#pragma once

#include "Client_StdDefines.h"
#include "KoukuLogicData.h"

NS_BEGIN(Client)

// Collider의 ENTER_AREA → 피해 RESULT 연결을 한 번에 저작할 입력이다.
// 수치·재진입·밀치기 정책을 Set_ColliderTriggerDamage가 검증하고 문서 후보에 적용한다.
// 피해 계산과 실제 player 이동은 Server가 담당하며 이 구조체는 실행 상태를 갖지 않는다.
// KoukuSaydonActionWorkbench.h의 CKoukuSaydonActionWorkbench::Set_ColliderTriggerDamage에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Collider.cpp의 CKoukuSaydonActionWorkbench::Set_ColliderTriggerDamage에서 매개변수로 받는다.
struct KOUKU_COLLIDER_DAMAGE_SETTINGS final
{
	// 비율 피해와 고정 피해 중 bFixedDamage가 선택한다. UI 입력의 음수도 검증 전까지 표현한다.
	int32_t iPercent = 10;
	bool bFixedDamage = false;
	int32_t iDamageAmount = 500;
	// 영역 재진입·밀치기 이후 재판정과 반복 간격(ms)을 서로 다른 정책으로 남긴다.
	bool bRearmOnExit = false, bRepeatAfterKnockback = false;
	uint32_t iRepeatIntervalMs = 0u;
	// 높이·범위는 m, 지속 시간은 ms, 방향 offset은 degree다. Server 결과 Logic으로 전달된다.
	double fPushHeightM = 0.0;
	double fPushRangeM = 0.0;
	uint32_t iPushMs = 0u;
	string strPushDirection = "AWAY_FROM_BOSS";
	bool bForcePush = false, bPushCanLeaveArena = false, bPushBallistic = false;
	double fPushYawOffsetDegrees = 0.0;
};

// Box Detail에서 입력 중인 Collider와 피해 Logic의 초안이다. UI 변경은 Apply 시 검증을 거쳐 문서에 반영된다.
struct KOUKU_COLLIDER_PANEL_STATE final
{
	string executionType = "DURATION";
	string executionEditId;
	string logicDefinitionId;
	int detailSection = 0;
	KOUKU_COLLIDER_DAMAGE_SETTINGS damageSettings;
	bool damageMode = false;
	bool detachDamage = false;
	bool damageDirty = false;

	// Collider 상세 UI는 별도 입력 복사본과 그 정의 ID를 보관해 Resources 입력과 구분한다.
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION logicValueDraft;
	string logicValueDraftId;
};
NS_END
