#pragma once

#include "Client_StdDefines.h"

// Resources의 설치 Animation 트리 하나를 소유한다. DevTool의 Update가 대기 명령을 가져가고,
// 화면에서는 문서의 append 가능 여부와 재생기가 반환한 마지막 표본을 읽는다.
#include "CompositionAnimationResource.h"
#include "CompositionResourceTree.h"
#include "CompositionWorkbenchSession.h"

NS_BEGIN(Client)

class ISequencerDocument;

class CSequencerAnimationBrowser final : public IWorkbenchAnimationBrowser
{
public:
	enum class ANIMATION_PREVIEW_TRANSPORT : uint8_t
	{
		NONE,
		PAUSE,
		RESUME,
		STOP
	};

	// SequencerPreviewSampling.cpp의 CDevTool_Manager::Update_SequencerPreviewDisplay에서 bPaused·bPlaying 필드에 값을 기록한다.
	// SequencerAnimationBrowser.cpp의 CSequencerAnimationBrowser::Render에서 bPaused 값을 읽는다.
	struct ANIMATION_PREVIEW_STATE final
	{
		string strPatternId;
		string strStatus;
		bool bPlaying = false;
		bool bPaused = false;
		uint32_t iClockMs = 0u;
		uint32_t iDurationMs = 0u;
	};

public:
	CSequencerAnimationBrowser(
		const vector<COMPOSITION_ANIMATION_RESOURCE>& clips, const string& status, function<bool()> hasPreviewRoute);

	// Resources를 그릴 때만 현재 문서·검색어를 빌린다. 포커스 결과는 공통 Ctrl+C의 대상을 정한다.
	bool Render(
		ISequencerDocument& document,
		COMPOSITION_CATEGORY category,
		const char* query,
		bool refresh,
		string& editStatus) override;
	void Copy_SelectedResource(string& editStatus) const;
	// 문서를 닫으면 아직 소비하지 않은 조작을 접는다. 문서 교체 시 호출자가 재생 표본도 초기화한다.
	void Cancel_PreviewRequests() noexcept;
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_CompositionResources
	void Refresh_AnimationResourceView(bool clipsReplaced, const string& status);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_CompositionResources
	bool Consume_ResourceRefreshRequest();

	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	// m_PendingAnimationPreview가 설정된 경우 또는 m_eAnimationPreviewTransport 값이 ANIMATION_PREVIEW_TRANSPORT::NONE와 다른 경우 true를 반환한다.
	bool Has_PendingAnimationPreviewCommand() const noexcept
	{
		return m_PendingAnimationPreview.has_value() ||
			   m_eAnimationPreviewTransport != ANIMATION_PREVIEW_TRANSPORT::NONE;
	}

	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	bool Consume_AnimationPreviewRequest(COMPOSITION_ANIMATION_RESOURCE& resource);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute (status에 state.strStatus 전달)
	void Set_AnimationPreviewStatus(string status);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	bool Consume_AnimationPreviewTransportRequest(ANIMATION_PREVIEW_TRANSPORT& transport);
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Claim
	void Set_AnimationPreviewState(ANIMATION_PREVIEW_STATE state);

	// 소유 객체의 m_AnimationPreviewState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAuthoringPreviewSession::Claim(AuthoringPreviewSession.cpp)
	const ANIMATION_PREVIEW_STATE& Get_AnimationPreviewState() const noexcept
	{
		return m_AnimationPreviewState;
	}

private:
	void Render_AnimationRow(bool& animationResourceFocused, bool hasPreviewRoute, size_t index);
	void Queue_AnimationPreview(const COMPOSITION_ANIMATION_RESOURCE& resource);
	static bool SameAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& left, const COMPOSITION_ANIMATION_RESOURCE& right);
	static bool ResourceTextMatches(string_view text, string_view query);

	// 세션 소유자가 현재 연결한 Update 경로를 조회한다. 선택 전환이 적용된 바로 그 Render에서 다시 확인한다.
	function<bool()> m_HasPreviewRoute;
	bool m_bResourceRefreshRequested = true;
	// CActionWorkbenchSessions의 CompositionWorkbench가 소유하는 설치 목록이다. 세션과 목록은 메인 스레드에서만 사용한다.
	const vector<COMPOSITION_ANIMATION_RESOURCE>& m_AnimationResources;

	// Refresh_AnimationResourceView가 inventory와 함께 교체한다. 원본 ID 문자열을 그대로 보존한 표시용 cache다.
	vector<string> m_AnimationResourceWidgetIds;
	COMPOSITION_RESOURCE_TREE_NODE m_AnimationResourceTree;
	string m_AnimationResourceQuery;
	bool m_bAnimationResourceTreeDirty = true;
	bool m_bAnimationResourceTreeOmitsBoss = false;

	// 선택과 재생 대기는 행 포인터 대신 값 복사본이다. 목록 refresh로 vector가 교체되어도 요청의 자원 식별이 유지된다.
	optional<COMPOSITION_ANIMATION_RESOURCE> m_SelectedAnimationResource;
	optional<COMPOSITION_ANIMATION_RESOURCE> m_PendingAnimationPreview;

	string m_strAnimationResourceStatus;
	string m_strAnimationBrowserStatus;

	ANIMATION_PREVIEW_TRANSPORT m_eAnimationPreviewTransport = ANIMATION_PREVIEW_TRANSPORT::NONE;
	ANIMATION_PREVIEW_STATE m_AnimationPreviewState;

};

NS_END
