#pragma once

#include "AreaLightAuthoringSession.h"
#include "Client_StdDefines.h"
#include "RenderingProfileService.h"

NS_BEGIN(Client)

class CDevTool_Manager;
class CLightResourceCatalog;
class CRenderingBenchmark;

// 한 Client의 렌더링·조명 저작 창과 미리보기, F7 측정을 함께 보관한다.
// 장면과 공유하는 프로필·광원 catalog의 소유권은 앱에 있다.
class CRenderingWorkbench final
{
public:
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	HRESULT Open(ID3D11Device* device);
	CRenderingBenchmark& AcquireBenchmark(ID3D11Device* device);
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_RenderingPreview
	void UpdatePreview(const CDevTool_Manager& tools);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render
	void UpdateMeasurement();
	// Release 창을 닫을 때 true를 반환하며 공용 창·입력 상태는 호출자가 정리한다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_RenderingAndLayout
	bool Render();

#ifdef _DEBUG
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	bool HasOtherLightAreaOpen(const string& areaId) const;
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool (lightId에 request.sourceItemId 전달)
	bool SelectMapLight(const string& areaId, const string& lightId, LEVEL level, string& status);
#endif

private:
#ifdef _DEBUG
	// 지도 광원·장면 프로필·재사용 광원 목록을 표시한다. 선택과 생성·저장·게시·재로드 버튼을 구분한다.
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render
	void RenderLightingWorkbench();
	// Area를 처음 열거나 바꿀 때 동일 저작 세션을 준비한다. 목록 열기 자체는 runtime preview를 켜지 않는다.
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightCategory
	void EnsureRenderingLightArea();
	// 현재 지도 광원을 검색·선택하여 기존 상세 editor를 같은 페이지에서 사용한다.
	void RenderLightCategory();
	// stable 선택 ID가 바뀌면 이전 preview를 멈추고 상세 패널 draft를 새 대상에 맞춘다.
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::SelectMapLight
	void SelectRenderingLight(const string& id, bool openDetailWindow = true);
	// 선택 prefix에 따라 지도 행·프로필·재사용 정의의 상세 입력을 나눈다. Save와 Publish는 별도 버튼으로 실행한다.
	// 대표 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render
	void RenderLightDetail();
	// 기존 profile draft와 Update_Profile 경계에 상세 입력을 전달한다. 저장·게시 자체는 상위 패널이 담당한다.
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	void RenderSceneProfileDetail();
	// 선택 광원의 재생·일시정지·seek를 조절한다. ms 길이는 세션 preview 상태이며 저작 문서의 수명을 저장하지 않는다.
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render
	void RenderLightSequencer();
	// preview를 먼저 멈추고 게시된 Area 광원을 재조회한다. 후속 실패가 앞선 정지나 목록 갱신까지 되돌리지는 않는다.
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool ReloadPublishedMapLights();
	// 이전 preview를 정지한 뒤 선택 종류의 anchor·복사 문서·profile을 준비한다. 실패해도 이전 재생을 복원하지 않는다.
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool StartLightingPreview();
	// 지도 문서 복사본에서 선택 광원을 켜고 나머지 행의 enabled는 보존한다. 검증 후 별도 preview runtime에 전달한다.
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::StartLightingPreview
	bool StageMapLightPreview();
	// 같은 Level에서 자신이 활성화한 profile을 계속 소유할 때 이전 profile 복원을 시도한다. 복원 결과와 별개로 preview 상태는 정리한다.
	// 대표 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render
	void StopLightingPreview();
	// Debug Update가 preview 시각과 프레임 광원을 갱신한다. 창 닫힘·Level 변경은 정지하고 anchor 실패는 해당 프레임 제출을 건너뛴다.
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::UpdatePreview
	void UpdateLightingPreview(bool toolVisible);

#endif
	CRenderingProfileService& m_RenderingProfiles;
	CLightResourceCatalog& m_LightResources;
	string& m_strRenderingStatus;
	unique_ptr<CRenderingBenchmark> m_pRenderingBenchmark;
	bool_t m_bRenderQualityDraftInitialized = false;
	RENDER_QUALITY_SETTINGS m_RenderQualityDraft = {};
	SCENE_RENDERING_PROFILE m_SceneRenderingDraft = {};
	string m_strRenderingDraftProfileId;
	string m_strRenderingSelectedProfileId;
	string m_strRenderingQualityProfileId;
	LEVEL m_eRenderingSelectedLevel = LEVEL::END;
	uint32_t m_iRenderingLastLevel = UINT32_MAX;
	char m_szRenderingNewProfileId[129]{};
	char m_szRenderingNewProfileName[257]{};
	// 조명 저작 세션과 목록 선택은 저장 문서의 상태를 보관한다. 아래 preview 시계·문서 복사본과 구분한다.
	CAreaLightAuthoringSession m_AreaLightSession;
	string m_strRenderingLightAreaAttempt;
	string m_strSelectedRenderingLightId = "@default-directional";
	int m_iRenderingLightCategory = 0;
	int m_iRenderingLightUsageCategory = 0;
	int m_iRenderingLightCreateUsage = 0;
	int m_iRenderingLightCreateAnchor = 0;
	int m_iRenderingLightCreateType = 2;
	char m_szRenderingLightName[129] = "Spotlight";
	// Light 카테고리 목록의 검색어다. 저장 문서나 광원 identity에는 포함되지 않는다.
	char m_szRenderingLightFilter[128]{};
	string m_strLightingStatus;
	// 미리보기 ID·이전 profile·Level을 함께 보관한다. Stop은 자신이 활성화한 profile을 여전히 소유할 때만 복원을 시도한다.
	string m_strLightPreviewResourceId;
	string m_strLightPreviewSelectionId;
	string m_strLightPreviewPreviousProfileId;
	string m_strLightPreviewSceneProfileId;
	shared_ptr<CMapLightPresentationRuntime> m_pLightSequencerMapPreview;
	std::chrono::steady_clock::time_point m_LightPreviewLastUpdate{};
	double m_fLightPreviewCursorMs = 0.0;
	int m_iLightPreviewLifetimeMs = 3000;
	bool_t m_bLightPreviewPaused = false;
	float4x4_t m_LightPreviewMapPivot{};
	uint32_t m_iLightPreviewLevel = UINT32_MAX;
	bool_t m_bLightingDebugWire = true;
	bool_t m_bLightResourcesWindowVisible = true;
	bool_t m_bLightDetailWindowVisible = true;
	bool_t m_bLightSequencerWindowVisible = true;
	bool_t m_bRenderingQualityWindowVisible = true;
	bool_t m_bResetLightingLayout = false;
	bool_t m_bPreviewMapLightDraft = true;
	shared_ptr<uint32_t> m_pLightPreviewSkipped = make_shared<uint32_t>(0u);

public:
	CRenderingWorkbench(CRenderingProfileService& profiles, CLightResourceCatalog& lights, string& profileStatus);
	~CRenderingWorkbench();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Shutdown();
};

NS_END
