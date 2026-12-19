#pragma once

// frame provider와 화면 합성 descriptor/실패 범위를 소비한다.
#include "PresentationProvider.h"
// 일시적인 광원 설명 LIGHT_DESC를 값으로 보관한다.
#include "Engine_RenderTypes.h"

NS_BEGIN(Engine)

// 채널별 설정 수·예상 제출 수·실제 시도와 결과다. suppressed도 정상적으로 처리한 시도에 포함한다.
// 주요 사용 위치 · Effect_Object.cpp의 Record_LocalSubmissionResult
struct PRESENTATION_CHANNEL_SUBMISSION_STATS final
{
	uint64_t iConfigured = 0u;
	uint64_t iExpected = 0u;
	uint64_t iAttempted = 0u;
	uint64_t iAccepted = 0u;
	uint64_t iSuppressed = 0u;
	uint64_t iFailed = 0u;
};

// 마지막 provider 제출의 집계다. completed와 committed는 GPU 렌더 성공을 뜻하지 않는다.
// Presentation_Manager.cpp의 Submit_FrameProviders가 한 번의 제공자 순회 결과를 m_LastSubmissionStats에 남긴다. 채널별 억제와 제공자 실패 여부는 이번 후보를 확정한 경우에도 따로 확인할 수 있다.
struct PRESENTATION_SUBMISSION_STATS final
{
	PRESENTATION_CHANNEL_SUBMISSION_STATS Lights;
	PRESENTATION_CHANNEL_SUBMISSION_STATS ScreenPosts;
	PRESENTATION_CHANNEL_SUBMISSION_STATS ScreenOverlays;
	uint64_t iProviderFailures = 0u;
	bool_t bCompleted = false;
	bool_t bCommitted = false;
};

// 렌더 프레임 동안 provider와 빛/화면 합성 후보를 소유하는 process singleton이다. 호출 직렬화는 렌더 흐름이 맡으며 내부 잠금은 없다.
class ENGINE_DLL CPresentation_Manager final
{
private:
	CPresentation_Manager();

public:
	// 오브젝트가 제출한 프레임 공급자와 렌더러가 소비할 조명·화면 효과를 Get()의 한 객체에 모은다.
	CPresentation_Manager(const CPresentation_Manager&) = delete;
	CPresentation_Manager& operator=(const CPresentation_Manager&) = delete;

public:
	static CPresentation_Manager& Get();

	// 동일 객체 주소의 중복 등록은 S_FALSE다. null 등록 실패는 기억해 다음 Submit에서 전체 실패로 처리한다.
	HRESULT Add_FrameProvider(shared_ptr<IPresentationProvider> pProvider);
	// 등록 목록을 인계하고 후보를 모은다. 격리된 provider만 취소할 수 있으며 전역 실패는 이번 전체 후보를 비운다.
	// S_FALSE도 정상 commit일 수 있다. 기능 억제 또는 격리 실패가 포함됐다는 결과다.
	HRESULT Submit_FrameProviders();
	// 각 Add는 비활성 채널이면 S_FALSE, 입력 거부면 실패, 보관 성공이면 S_OK다. 활성 제출 중에는 시도 결과를 집계한다.
	HRESULT Add_TransientLight(const LIGHT_DESC& LightDesc);
	HRESULT Add_ScreenPost(const PRESENTATION_SCREEN_POST_DESC& ScreenPostDesc);
	HRESULT Add_ScreenOverlay(const PRESENTATION_SCREEN_OVERLAY_DESC& ScreenOverlayDesc);
	// 최근 처리에서 기록한 실패 범위를 차용한다. 다음 제출/Add/검증 기록이 값을 바꿀 수 있다.
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Submit_Presentation
	PRESENTATION_FAILURE_SCOPE Get_LastFailureScope() const
	{
		return m_eLastFailureScope;
	}
	// provider가 설정된 수와 이번 실제 제출 예정 수를 누적한다. Submit transaction 밖에서는 기록하지 않는다.
	void Register_ProviderSubmissionExpectation(
		uint64_t iConfiguredLightCount,
		uint64_t iExpectedLightCount,
		uint64_t iConfiguredScreenPostCount,
		uint64_t iExpectedScreenPostCount);
	void Register_ProviderScreenOverlayExpectation(
		uint64_t iConfiguredScreenOverlayCount, uint64_t iExpectedScreenOverlayCount);
	// Add 전에 provider가 거부한 입력을 실패 시도로 기록한다. transaction 밖에서도 실패 범위 값은 바꾼다.
	void Record_TransientLightValidationFailure();
	void Record_ScreenPostValidationFailure();
	void Record_ScreenOverlayValidationFailure();
	// 내부 집계의 차용 참조다. 다음 Submit/기록 호출이 내용을 바꾸므로 영구 snapshot이면 복사해야 한다.
	// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CPresentation_Manager::Get_LastSubmissionStats에 대한 명시적 호출식을 확인하지 못했다.
	const PRESENTATION_SUBMISSION_STATS& Get_LastSubmissionStats() const
	{
		return m_LastSubmissionStats;
	}
	// 이번 frame의 소유 배열을 차용한다. Add/Clear/다음 Submit 이후 원소 주소와 값의 유효성을 보장하지 않는다.
	// 대표 호출 위치 · Effect_DocumentRenderer_MaterialBinding.cpp의 CEffectDocumentRenderer::Bind_MaterialInputs
	const vector<LIGHT_DESC>& Get_TransientLights() const
	{
		return m_TransientLights;
	}
	// 대표 호출 위치 · Renderer.cpp의 CRenderer::Render_SceneReplacements
	// 렌더러의 화면 후처리 패스가 현재 수집된 화면 효과 요청 목록을 조회한다. 목록의 수명은 연출 관리자가 관리한다.
	const vector<PRESENTATION_SCREEN_POST_DESC>& Get_ScreenPosts() const
	{
		return m_ScreenPosts;
	}
	// 대표 호출 위치 · Renderer.cpp의 CRenderer::Render_ScreenPosts
	// 렌더러가 화면 위에 합성할 요청을 읽도록 관리자의 현재 오버레이 목록을 제공한다.
	const vector<PRESENTATION_SCREEN_OVERLAY_DESC>& Get_ScreenOverlays() const
	{
		return m_ScreenOverlays;
	}
	// 각 Clear는 보관 후보만 비운다. 마지막 집계/개수/실패 범위/활성 옵션은 초기화하지 않는다.
	void Clear_TransientLights();
	void Clear_ScreenPosts();
	void Clear_ScreenOverlays();
	void Clear_Frame();
	// 다음 Add의 수락 여부를 정한다. 이미 보관한 후보를 즉시 제거하거나 저작 설정을 저장하지 않는다.
	// 호출 위치 · PointLightFalloffContractHarness.cpp의 wmain
	void Set_TransientLightsEnabled(bool_t bEnabled)
	{
		m_bTransientLightsEnabled = bEnabled;
	}
	// 화면 후처리 요청을 사용할지 정하는 관리자 상태를 설정한다. bEnabled 자체는 개별 효과의 강도를 바꾸지 않는다.
	// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CPresentation_Manager::Set_ScreenPostsEnabled에 대한 명시적 호출식을 확인하지 못했다.
	void Set_ScreenPostsEnabled(bool_t bEnabled)
	{
		m_bScreenPostsEnabled = bEnabled;
	}
	// UI·도구가 화면 오버레이 수집을 허용할지 관리자에 지정한다. 다음 수집이 이 플래그를 검사한다.
	// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CPresentation_Manager::Set_ScreenOverlaysEnabled에 대한 명시적 호출식을 확인하지 못했다.
	void Set_ScreenOverlaysEnabled(bool_t bEnabled)
	{
		m_bScreenOverlaysEnabled = bEnabled;
	}
	// 호출 위치 · RenderingBenchmark.cpp의 ComparisonConditions
	// 현재 일시 조명 요청을 받아들이도록 설정됐는지 검사해 연출 옵션의 상태를 조회한다.
	bool_t Are_TransientLightsEnabled() const
	{
		return m_bTransientLightsEnabled;
	}
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock
	// 화면 후처리가 활성인지 조회해 수집·표시 코드가 현재 옵션을 반영하도록 한다.
	bool_t Are_ScreenPostsEnabled() const
	{
		return m_bScreenPostsEnabled;
	}
	// 화면 오버레이 요청을 받을 수 있는 상태인지 읽어 연출 옵션의 현재값을 제공한다.
	// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CPresentation_Manager::Are_ScreenOverlaysEnabled에 대한 명시적 호출식을 확인하지 못했다.
	bool_t Are_ScreenOverlaysEnabled() const
	{
		return m_bScreenOverlaysEnabled;
	}
	// 마지막 성공한 제출의 개수다. Submit 시작 때 0으로 초기화하며 Clear_Frame 뒤에도 최근 결과로 남는다.
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	uint32_t Get_LastTransientLightCount() const
	{
		return m_iLastTransientLightCount;
	}
	// 관리자가 마지막으로 집계한 후처리 항목 수를 반환한다. 새 요청을 수집하거나 GPU를 조회하지 않는다.
	// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CPresentation_Manager::Get_LastScreenPostCount에 대한 명시적 호출식을 확인하지 못했다.
	uint32_t Get_LastScreenPostCount() const
	{
		return m_iLastScreenPostCount;
	}
	// 최근 수집에서 저장한 화면 오버레이 개수를 반환해 진단 화면이 해당 프레임의 연출량을 표시할 수 있게 한다.
	// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CPresentation_Manager::Get_LastScreenOverlayCount에 대한 명시적 호출식을 확인하지 못했다.
	uint32_t Get_LastScreenOverlayCount() const
	{
		return m_iLastScreenOverlayCount;
	}
	// Shader_Deferred의 g_LightInstances 배열 크기다. draw 한 묶음의 크기이며 frame 전체 상한이 아니다.
	static constexpr uint32_t LIGHT_RENDER_BATCH_SIZE = 400u;

private:
	// 다음 Submit까지 provider 수명을 유지한다. 각 descriptor의 COM/shared_ptr도 소비가 끝날 때까지 자원을 소유한다.
	vector<shared_ptr<IPresentationProvider>> m_FrameProviders;
	vector<LIGHT_DESC> m_TransientLights;
	vector<PRESENTATION_SCREEN_POST_DESC> m_ScreenPosts;
	vector<PRESENTATION_SCREEN_OVERLAY_DESC> m_ScreenOverlays;
	bool_t m_bTransientLightsEnabled = true;
	bool_t m_bScreenPostsEnabled = true;
	bool_t m_bScreenOverlaysEnabled = true;
	bool_t m_bSubmissionTransactionActive = false;
	uint32_t m_iLastTransientLightCount = {};
	uint32_t m_iLastScreenPostCount = {};
	uint32_t m_iLastScreenOverlayCount = {};
	PRESENTATION_SUBMISSION_STATS m_LastSubmissionStats;
	PRESENTATION_FAILURE_SCOPE m_eLastFailureScope = PRESENTATION_FAILURE_SCOPE::NONE;
	// null provider 등록 오류를 다음 frame 제출 경계로 전달한다. Clear_Frame만으로는 이 보류 실패를 지우지 않는다.
	HRESULT m_hPendingProviderFailure = S_OK;

};

NS_END
