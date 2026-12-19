#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(LostArk::Shared)
struct S2C_COLOSSEUM_MATCH_STATE;
NS_END

NS_BEGIN(Client)
class CCamera_Free;
class CClientReplication;

// Read-only match presentation. The Level owns the server state/clock and consumes
// the Bern-return intent through IPlayerCommandSink; this view never sends packets.
class CColosseumMatchView final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CColosseumMatchView& operator=(const CColosseumMatchView&) = delete;
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	void Update(
		f32_t delta,
		const CClientReplication& replication,
		const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& state,
		double serverTick);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render
	void Render();
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Is_ColosseumIntroActive
	bool_t Is_CinematicActive() const;
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	bool_t Consume_ReturnIntent();
	const string& Get_Status() const;

#ifdef _DEBUG
	// Presentation only: never changes replication or submits a match/return command.
	enum class DEBUG_PREVIEW
	{
		NONE,
		VICTORY_CUTSCENE,
		SCORE_HUD,
		VICTORY_UI,
		DEFEAT_UI
	};
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	bool_t Play_DebugPreview(DEBUG_PREVIEW preview, const CClientReplication& replication);
	// 대표 호출 위치 · ColosseumMatchView.cpp의 CColosseumMatchView::Play_DebugPreview
	void Update_DebugPreview(f32_t delta, const CClientReplication& replication);
	// 대표 호출 위치 · ColosseumMatchView.cpp의 CColosseumMatchView::Update
	void Stop_DebugPreview();
	// 대표 호출 위치 · ColosseumMatchView.cpp의 CColosseumMatchView::Update
	bool_t Is_DebugPreviewActive() const;
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	bool_t Is_DebugPreviewPaused() const;
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	void Set_DebugPreviewPaused(bool_t paused);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	f32_t Get_DebugPreviewClockMs() const;
#endif

private:
	// 대표 호출 위치 · ColosseumMatchView.cpp의 CColosseumMatchView::Update
	void Sample_Presentation(const CClientReplication& replication, bool allowReturn);
	struct IMPLEMENTATION;
	unique_ptr<IMPLEMENTATION> m_Impl;

public:
	CColosseumMatchView();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CColosseumMatchView(const CColosseumMatchView&) = delete;
	~CColosseumMatchView();
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	bool_t Initialize(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		uint32_t level,
		const shared_ptr<CCamera_Free>& camera);
};
NS_END
