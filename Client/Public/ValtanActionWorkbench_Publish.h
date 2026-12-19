#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

enum class VALTAN_POST_SAVE_STATE : uint8_t
{
	IDLE,
	SOURCE_COMMITTED,
	APPLY_FAILED,
	PUBLISH_RUNNING,
	PUBLISH_FAILED,
	PUBLISHED_RESTART_REQUIRED,
};

// 작업을 제출할 때 해당 도구의 draft 세대와 후보 내용을 고정한다.
// 완료 통지를 받은 도구는 이 사본으로 세대를 확인해 저장 중 작성한 변경을 보존한다.
// ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload에서 candidateBytes·generation 필드에 값을 기록한다.
struct VALTAN_WORKBENCH_SAVE_OWNER
{
	uint64_t generation = 0u;
	string candidateBytes;
	bool participates = false;
};

// 워크벤치 하나의 저장 작업과 그 작업에서 확정된 게시 revision을 함께 보관한다.
// source 저장 후 재열기나 게시가 실패하면 확정된 revision으로 재시도한다.
// ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState에서 applyStatus·jobId 필드에 값을 기록한다.
// ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload에서 applyStatus·jobId 값을 읽는다.
struct VALTAN_WORKBENCH_PUBLISH_STATE
{
	uint64_t jobId = 0u;
	VALTAN_WORKBENCH_SAVE_OWNER patternSound;
	VALTAN_WORKBENCH_SAVE_OWNER effectV2;
	VALTAN_WORKBENCH_SAVE_OWNER combatObjectSound;
	VALTAN_WORKBENCH_SAVE_OWNER patternShake;
	bool publishRuntime = false;
	bool selectAfterSave = false;

	VALTAN_POST_SAVE_STATE phase = VALTAN_POST_SAVE_STATE::IDLE;
	string sourceRevision;
	string applyStatus;
};
NS_END
