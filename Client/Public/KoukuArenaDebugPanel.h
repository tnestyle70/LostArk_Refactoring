#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

class CLevel_KoukuSaydonArena;
class CKoukuCompositionEditor;
using CKoukuSaydonActionWorkbench = CKoukuCompositionEditor;
class CKoukuSaydonCompositionDocument;

// F1 창을 다시 열 때는 같은 draft를 쓰고, 다음 앱 인스턴스에서는 새로 시작한다.
class CKoukuArenaDebugPanel final
{
public:
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	void Render_Sight(CLevel_KoukuSaydonArena& arena, const CKoukuSaydonActionWorkbench* workbench);
#ifdef _DEBUG
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	void Render_EncoreRotation(CLevel_KoukuSaydonArena& arena);
#endif
private:
	unique_ptr<CKoukuSaydonCompositionDocument> m_GazeDocument;
	bool m_GazeLoadAttempted = false, m_GazeLoaded = false;
	bool m_FollowLogicValues = true;
	float m_GazeHalfAngle = 45.f, m_GazeDistance = 30.f;
	string m_GazeStatus, m_GazeLogicId;
#ifdef _DEBUG
	bool m_RotationLoaded = false, m_RotationPreview = false;
	float m_BaselineYaw = 0.f, m_TargetYaw = 0.f;
	string m_RotationStatus;
#endif

public:
	CKoukuArenaDebugPanel();
	~CKoukuArenaDebugPanel();
};
NS_END
