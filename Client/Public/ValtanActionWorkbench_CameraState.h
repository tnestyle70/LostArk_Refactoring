#pragma once

#include "Client_StdDefines.h"
#include "DeveloperToolCommands.h"
#include "EffectRecoveryCamera.h"

NS_BEGIN(Client)

// 복구 Camera를 현재 패턴에 연결하는 명령과 창 열기 요청을 세션마다 보관한다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources에서 inventoryRead·openRequested 필드에 값을 기록한다.
struct VALTAN_CAMERA_PANEL_STATE final
{
	bool openRequested = false;
	ISequencerAuthoringCommands* pAuthoring = nullptr;
	vector<EFFECT_RECOVERY_CAMERA_RESOURCE> resources;
	array<char, 256> search{};
	string inventoryStatus;
	bool inventoryRead = false;
	string cueId;
};
NS_END
