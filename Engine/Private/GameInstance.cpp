#include "Input_Device.h" // 전역 이름 검색에 Engine::POINT가 들어오기 전에 DirectInput 헤더를 읽어 POINT 이름이 충돌하지 않게 한다.
#include "Engine_StdDefines.h"
#include "GameInstance.h"
#include "Engine_InitTypes.h"
#include "Engine_RenderTypes.h"
#include "Shadow.h"
#include "Picking.h"
#include "Frustum.h"
#include "Renderer.h"
#include "PipeLine.h"
#include "Font_Manager.h"
#ifdef _WIN64
#include "Sound/Sound_Manager.h"
#endif
#include "Light_Manager.h"
#include "Timer_Manager.h"
#include "Level_Manager.h"
#include "Target_Manager.h"
#include "Object_Manager.h"
#include "Graphic_Device.h"
#include "Prototype_Manager.h"
#include "Profiler.h"
#include "Physics_Manager.h"

NS_BEGIN(Engine)
// 대표 호출 위치 · ClientWindowDisplay.cpp의 CClientWindowDisplay::Resize_ToClient
// width와 height는 새 백버퍼의 픽셀 수다. 크기가 바뀌면 후처리 타깃을 먼저 준비하고 백버퍼 교체 성공 뒤에 렌더러와 viewport 크기에 반영한다.
HRESULT CGameInstance::Resize_Viewport(uint32_t width, uint32_t height)
{
	// 판단 1. 0 픽셀 또는 장치가 지원하는 텍스처 한도를 넘는 요청은 출력 참조를 풀기 전에 거절한다.
	if (!m_pGraphic_Device || !m_pTarget_Manager || !m_pRenderer || width == 0u || height == 0u ||
		width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
	{
		return E_INVALIDARG;
	}

	// 판단 1-1. 크기가 같으면 후처리 텍스처를 다시 만들 필요가 없다. 출력 타깃 참조를 놓고 그래픽 장치의 백버퍼만 확인한다.
	if (m_vViewportDesc.x == static_cast<f32_t>(width) && m_vViewportDesc.y == static_cast<f32_t>(height))
	{
		m_pTarget_Manager->Release_OutputReferences();
		return m_pGraphic_Device->Resize_BackBuffer(width, height);
	}

	try
	{
		// 판단 2. 후처리 후보를 먼저 만든다. 생성에 실패했을 때 화면을 그리던 예전 타깃과 뷰포트 크기를 계속 쓸 수 있다.
		CRenderer::VIEWPORT_RESIZE_STATE staged;
		HRESULT result = m_pRenderer->Stage_ViewportResize(width, height, *m_pTarget_Manager, staged);

		if (FAILED(result))
		{
			return result;
		}

		m_pTarget_Manager->Release_OutputReferences();
		// 판단 2-1. 백버퍼까지 새 크기로 바꾼 뒤에만 준비한 후처리 타깃을 공개한다. 실패하면 아래의 교체와 뷰포트 크기 기록을 건너뛴다.
		result = m_pGraphic_Device->Resize_BackBuffer(width, height);

		if (FAILED(result))
		{
			return result;
		}

		// GPU 자원 준비가 모두 성공한 뒤 새 크기를 한 번에 공개한다.
		m_pRenderer->Commit_ViewportResize(*m_pTarget_Manager, staged);
		m_vViewportDesc = float2_t(static_cast<f32_t>(width), static_cast<f32_t>(height));
		return S_OK;
	}
	catch (const std::bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}
}

// 대표 호출 위치 · ClientWindowDisplay.cpp의 CClientWindowDisplay::Apply
// fullscreen과 요청 해상도를 그래픽 장치에 전달한다. 창 배치와 후속 viewport 갱신 순서는 Client의 화면 전환 코드가 맡는다.
HRESULT CGameInstance::Set_FullscreenMode(bool fullscreen, uint32_t width, uint32_t height)
{
	return m_pGraphic_Device ? m_pGraphic_Device->Set_FullscreenMode(fullscreen, width, height) : E_FAIL;
}

// 대표 호출 위치 · GameInstance.cpp의 CGameInstance::Update_Engine
// 입력 장치를 한 번 샘플링하고 준비 플래그를 세운다. 같은 프레임에서 제품 UI와 객체가 같은 키 전이를 읽는다.
void CGameInstance::Begin_InputFrame()
{
	// 판단 1. UI가 먼저 입력을 읽었으면 폴링을 반복하지 않는다. 같은 프레임의 눌림·놓임을 게임 객체도 같은 전이로 읽어야 한다.
	if (m_bInputFramePrepared)
	{
		return;
	}

	// CProfilerScope scope(m_pProfiler.get(), "Engine.Input.Update");
	m_pInput_Device->Update();
	m_bInputFramePrepared = true;
}

// 호출 위치 · MainApp.cpp의 CMainApp::Update
// fTimeDelta는 렌더 프레임 사이의 경과 초다. 객체의 우선 갱신과 카메라 확정 뒤 일반 갱신·물리·물리 후처리를 수행하고, 활성 레벨 갱신 뒤 객체의 Update_Late로 넘어간다.
void CGameInstance::Update_Engine(f32_t fTimeDelta)
{
	/* Renderer의 안개 시계를 프레임마다 한 번 갱신해 각 화면 pass가 같은 시간을 사용한다. */
	m_pRenderer->Advance_PresentationClock(fTimeDelta);

	CProfiler* const pProfiler = m_pProfiler.get();

	// 판단 1. 제품 UI가 읽은 입력을 객체와 레벨도 사용한다. 독립 엔진 호출자는 여기서 처음 채집한다.
	if (!m_bInputFramePrepared)
	{
		Begin_InputFrame();
	}

	m_bInputFramePrepared = false;
#ifdef _WIN64
	{
		// CProfilerScope scope(pProfiler, "Engine.Sound.Update");
		m_pSound_Manager->Update();
	}
#endif
	{
		// CProfilerScope scope(pProfiler, "Engine.PriorityUpdate");
		m_pObject_Manager->Update_Priority(fTimeDelta);
	}

	{
		// CProfilerScope scope(pProfiler, "Engine.Camera.Update");
		// 판단 2. 우선 갱신이 끝난 시점의 카메라를 확정한다. 일반 객체 갱신은 방금 반영한 시점의 뷰·투영 상태를 읽는다.
		Refresh_CameraState();
	}

	{
		// CProfilerScope scope(pProfiler, "Engine.ObjectUpdate");
		m_pObject_Manager->Update(fTimeDelta);
	}
	{
		// CProfilerScope scope(pProfiler, "Engine.Physics");
		m_pPhysics_Manager->Update(fTimeDelta);
	}
	{
		// CProfilerScope scope(pProfiler, "Engine.PostPhysicsUpdate");
		// 판단 3. 물리 스텝 뒤에 객체가 결과를 읽도록 분리한다. 뒤따르는 레벨과 늦은 갱신은 이미 반영된 변환을 바탕으로 렌더 대상을 정한다.
		m_pObject_Manager->Post_Physics_Update(fTimeDelta);
	}

	/* Level의 확정 Transform·추적 카메라를 먼저 갱신한 뒤 렌더 제출과 frustum 판정을 수행한다. */
	{
		// CProfilerScope scope(pProfiler, "Engine.LevelUpdate");
		m_pLevel_Manager->Update(fTimeDelta);
	}
	{
		// CProfilerScope scope(pProfiler, "Engine.LateUpdate");
		m_pObject_Manager->Update_Late(fTimeDelta);
	}
}

// 호출 위치 · Renderer.cpp의 CRenderer::Draw
// 현재 카메라가 확정된 뒤 Object_Manager가 등록된 Layer의 가시 후보를 모아 이번 렌더 패스에 제출한다.
void CGameInstance::Submit_FinalCameraObjects()
{
	m_pObject_Manager->Submit_FinalCamera();
}

// 대표 호출 위치 · MainApp.cpp의 CMainApp::Render_Begin
// pClearColor가 가리키는 RGBA로 백버퍼를 지운 뒤 깊이 버퍼를 초기화한다. 첫 실패에서 중단해 프레임 호출자에게 E_FAIL을 돌려준다.
HRESULT CGameInstance::Render_Begin(const float4_t* pClearColor)
{
	// 판단 1. 새 색 버퍼 준비에 실패하면 이전 프레임의 픽셀이 남을 수 있다. 깊이 초기화와 렌더 단계로 넘어가지 않는다.
	if (FAILED(m_pGraphic_Device->Clear_BackBuffer_View(pClearColor)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pGraphic_Device->Clear_DepthStencil_View()))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · MainApp.cpp의 CMainApp::Render_Level
// staticOcclusionAllowed를 렌더 큐의 Draw에 전달한다. Draw가 성공해야 현재 레벨의 추가 렌더를 호출하며 먼저 실패한 HRESULT를 반환한다.
HRESULT CGameInstance::Render(const bool staticOcclusionAllowed)
{
	const HRESULT hDrawResult = m_pRenderer->Draw(staticOcclusionAllowed);

	// 판단 1. 렌더러가 제출한 패스의 첫 실패를 호출자에게 돌려준다. 불완전한 장면에 레벨별 그리기를 이어 붙이지 않는다.
	if (FAILED(hDrawResult))
	{
		return hDrawResult;
	}

	const HRESULT hLevelResult = m_pLevel_Manager->Render();

	if (FAILED(hLevelResult))
	{
		return hLevelResult;
	}

	return S_OK;
}

// 호출 위치 · MainApp.cpp의 CMainApp::Render_End
// 주 swap chain에 완성한 백버퍼를 Present하고 장치의 결과를 그대로 프레임 호출자에게 돌려준다.
HRESULT CGameInstance::Render_End()
{
	return m_pGraphic_Device->Present();
}

// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Recover_FromFailure
// iClearLevelID가 가리키는 슬롯의 객체, 원형, 물리 자원을 차례로 해제한다. 중간 실패 전에 해제한 자원은 복구하지 않는다.
HRESULT CGameInstance::Clear_Resources(uint32_t iClearLevelID)
{
	// 판단 1. iClearLevelID가 가리키는 슬롯의 객체, 원형, 물리 자원을 차례로 해제한다. 중간 실패 전에 해제한 자원은 복구하지 않는다.
	if (FAILED(m_pObject_Manager->Clear(iClearLevelID)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pPrototype_Manager->Clear(iClearLevelID)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pPhysics_Manager->Clear(iClearLevelID)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_FreeCamera
// byKeyID는 DirectInput 키 인덱스다. 입력 차단 중에는 0, 허용 중에는 마지막으로 채집한 키 상태 바이트를 돌려준다.
int8_t CGameInstance::Get_DIKeyState(uint8_t byKeyID)
{
	return m_pInput_Device->Get_DIKeyState(byKeyID);
}

// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Shortcuts
// 이번 샘플에서 눌리고 직전 샘플에서는 떼어져 있던 키만 true다. 입력 차단은 게임 쪽의 눌림 판정에도 적용한다.
bool_t CGameInstance::Get_DIKeyPressed(uint8_t byKeyID)
{
	return m_pInput_Device->Get_DIKeyPressed(byKeyID);
}

// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_FreeCamera
// 제품 UI가 게임 입력을 차단한 동안에도 키를 읽는 경로다. 입력 장치·포커스·유효한 키 샘플이 필요하다.
int8_t CGameInstance::Get_DIKeyStateRaw(uint8_t byKeyID) const
{
	return nullptr != m_pInput_Device ? m_pInput_Device->Get_DIKeyStateRaw(byKeyID) : 0;
}

// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Shortcuts
// 키보드가 준비된 프레임에서 byKeyID의 상승 에지만 조회한다. 게임 입력 차단 중인 단축키 처리에도 사용한다.
bool_t CGameInstance::Get_DIKeyPressedRaw(uint8_t byKeyID) const
{
	return nullptr != m_pInput_Device && m_pInput_Device->Get_DIKeyPressedRaw(byKeyID);
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryInteraction
// eMouse로 선택한 버튼의 해제 여부까지 추적한다. UI가 소비한 누름이 버튼을 계속 누른 동안 게임 명령으로 이어지지 않게 한다.
int8_t CGameInstance::Get_DIMouseState(DIM eMouse)
{
	return m_pInput_Device->Get_DIMouseState(eMouse);
}

// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_VehicleOrbitInput
// eMouse 버튼의 이번 프레임 누름을 읽는다. 포커스 복귀 뒤 버튼 해제를 기다리는 동안은 0이다.
int8_t CGameInstance::Get_DIMouseStateRaw(DIM eMouse) const
{
	return nullptr != m_pInput_Device ? m_pInput_Device->Get_DIMouseStateRaw(eMouse) : 0;
}

// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_VehicleOrbitInput
// eMouseState로 X·Y 상대 이동 또는 휠 변위를 고른다. 마우스 입력이 차단된 프레임은 0을 돌려준다.
int32_t CGameInstance::Get_DIMouseMove(DIMM eMouseState)
{
	return m_pInput_Device->Get_DIMouseMove(eMouseState);
}

// 대표 호출 위치 · MainApp.cpp의 CMainApp::Free
// 키보드와 마우스의 게임 입력 허용 상태를 따로 갱신한다. 마우스 차단이 풀릴 때 이미 누른 버튼은 해제 시점까지 추적한다.
void CGameInstance::SetInputBlocked(bool_t bKeyboardBlocked, bool_t bMouseBlocked)
{
	if (nullptr != m_pInput_Device)
	{
		m_pInput_Device->SetInputBlocked(bKeyboardBlocked, bMouseBlocked);
	}
}

// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Update_InspectionPicking
// eMouse 한 버튼에 차단 플래그와 해제 대기를 적용해 다른 버튼의 게임 입력을 유지한다.
void CGameInstance::SetMouseButtonBlocked(DIM eMouse, bool_t blocked)
{
	if (nullptr != m_pInput_Device)
	{
		m_pInput_Device->SetMouseButtonBlocked(eMouse, blocked);
	}
}

// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
// 게임 쪽 키 조회에 적용할 현재 차단 상태를 읽는다. 장치가 생성되기 전에는 false를 돌려준다.
bool_t CGameInstance::IsKeyboardInputBlocked() const
{
	return nullptr != m_pInput_Device && m_pInput_Device->IsKeyboardInputBlocked();
}

// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_VehicleOrbitInput
// 게임 쪽 포인터 이동에 적용할 차단 상태를 읽는다. 버튼별 차단 여부는 해당 버튼을 조회할 때 함께 판정한다.
bool_t CGameInstance::IsMouseInputBlocked() const
{
	return nullptr != m_pInput_Device && m_pInput_Device->IsMouseInputBlocked();
}

// 대표 호출 위치 · GameInstance.cpp의 CGameInstance::Update_Engine
// PipeLine의 파생 행렬을 먼저 갱신한 뒤 새 뷰·투영 행렬로 월드 공간 절두체를 다시 계산한다.
void CGameInstance::Refresh_CameraState()
{
	m_pPipeLine->Update();
	m_pFrustum->Update_InWorldSpace();
}

HRESULT CGameInstance::Rollback_Initialization(
	ComPtr<ID3D11Device>& pOutDevice, ComPtr<ID3D11DeviceContext>& pOutContext)
{
	Release_Engine();
	pOutDevice.Reset();
	pOutContext.Reset();

	return E_FAIL;
}

NS_END

#ifdef _WIN64
// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Preview_ValtanSoundAsset
// path의 소리를 ageMs 위치에서 시작한다. paused·playbackRate·endMs를 채널에 전달하고, 재생 제어에 쓸 핸들을 반환한다. 관리자가 없으면 0이다.
uint64_t CGameInstance::Play_SoundCue(
	const wstring_t& path, f32_t volume, uint32_t ageMs, bool_t paused, f32_t playbackRate, uint32_t endMs)
{
	return m_pSound_Manager ? m_pSound_Manager->Play_SoundCue(path, volume, ageMs, paused, playbackRate, endMs) : 0u;
}
// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Rebuild_ValtanPatternPreviewSounds
// path에 해당하는 음원의 길이를 밀리초 단위로 조회한다. true일 때 호출자가 durationMs를 사용한다.
bool_t CGameInstance::Get_SoundDurationMs(const wstring_t& path, uint32_t& durationMs)
{
	return m_pSound_Manager && m_pSound_Manager->Get_SoundDurationMs(path, durationMs);
}
// 대표 호출 위치 · Character.cpp의 CCharacter::Update_CombatSoundAudience
// handle로 재생 채널이 아직 살아 있는지 조회한다. 관리자가 없을 때도 false다.
bool_t CGameInstance::Is_SoundCueActive(uint64_t handle) const
{
	return m_pSound_Manager && m_pSound_Manager->Is_SoundCueActive(handle);
}
// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Sample_ValtanPatternPreviewSounds
// 재생 핸들 하나의 일시정지 상태를 paused로 변경한다. 사운드 관리자가 아직 없으면 요청을 건너뛴다.
void CGameInstance::Pause_SoundCue(uint64_t handle, bool_t paused)
{
	// 판단 1. 재생 핸들 하나의 일시정지 상태를 paused로 변경한다. 사운드 관리자가 아직 없으면 요청을 건너뛴다.
	if (m_pSound_Manager)
	{
		m_pSound_Manager->Pause_SoundCue(handle, paused);
	}
}
// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Sample_ValtanPatternPreviewSounds
// handle의 재생 속도 배수를 rate로 조정해 시퀀서 재생 속도 변경을 해당 채널에 전달한다.
void CGameInstance::Set_SoundCuePlaybackRate(uint64_t handle, f32_t rate)
{
	if (m_pSound_Manager)
	{
		m_pSound_Manager->Set_SoundCuePlaybackRate(handle, rate);
	}
}
// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Sample_ValtanPatternPreviewSounds
// handle의 채널에 ageMs 단위의 재생 위치를 전달해 시퀀서 탐색을 소리에 반영한다.
void CGameInstance::Seek_SoundCue(uint64_t handle, uint32_t ageMs)
{
	// 판단 1. handle의 채널에 ageMs 단위의 재생 위치를 전달해 시퀀서 탐색을 소리에 반영한다.
	if (m_pSound_Manager)
	{
		m_pSound_Manager->Seek_SoundCue(handle, ageMs);
	}
}
// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Sounds
// handle의 재생 위치와 목표 ageMs를 비교하도록 요청한다. maxDriftMs는 위치를 보정하기 전에 허용하는 밀리초 차이다.
bool_t CGameInstance::Synchronize_SoundCue(uint64_t handle, uint32_t ageMs, uint32_t maxDriftMs)
{
	return m_pSound_Manager && m_pSound_Manager->Synchronize_SoundCue(handle, ageMs, maxDriftMs);
}
// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Reset_ValtanPatternPreviewSounds
// handle에 대응하는 소리를 중단한다. 다른 실행이 보유한 핸들은 이 요청에서 다루지 않는다.
void CGameInstance::Stop_SoundCue(uint64_t handle)
{
	// 판단 1. handle에 대응하는 소리를 중단한다. 다른 실행이 보유한 핸들은 이 요청에서 다루지 않는다.
	if (m_pSound_Manager)
	{
		m_pSound_Manager->Stop_SoundCue(handle);
	}
}

// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Preview_ValtanSoundAsset
// 사운드 관리자가 strSoundFilePath에 해당하는 음원을 fVolume으로 재생한다. 카테고리 오버로드에서는 지정 채널 그룹의 볼륨 정책도 적용한다.
HRESULT CGameInstance::Play_Sound(const wstring_t& strSoundFilePath, f32_t fVolume)
{
	return m_pSound_Manager->Play_Sound(strSoundFilePath, fVolume);
}

// 사운드 관리자가 strSoundFilePath에 해당하는 음원을 fVolume으로 재생한다. 카테고리 오버로드에서는 지정 채널 그룹의 볼륨 정책도 적용한다.
// 호출 위치 · UISoundPlayer.cpp의 Play_UISound가 INTERFACE 카테고리를 세 번째 인수로 지정하여 이 오버로드를 호출한다.
HRESULT CGameInstance::Play_Sound(const wstring_t& strSoundFilePath, f32_t fVolume, SOUND_CATEGORY eCategory)
{
	return m_pSound_Manager ? m_pSound_Manager->Play_Sound(strSoundFilePath, fVolume, eCategory) : E_FAIL;
}

// 경로와 루프 여부에 해당하는 음원을 미리 준비해 나중에 재생할 때 사용할 수 있게 한다. 이 요청만으로 채널을 재생하지 않는다.
// 호출 위치 · UISoundPlayer.cpp의 Prepare_UISounds.
HRESULT CGameInstance::Prepare_Sound(const wstring_t& strSoundFilePath, bool_t bLoop)
{
	return m_pSound_Manager ? m_pSound_Manager->Prepare_Sound(strSoundFilePath, bLoop) : E_FAIL;
}

// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update_ItemUpgradeReforgeButton
// 사운드 관리자에 반복 채널 재생을 요청한다. 이후 Stop_LoopingSound가 해당 채널을 정리한다.
HRESULT CGameInstance::Play_LoopingSound(const wstring_t& strSoundFilePath, f32_t fVolume)
{
	return nullptr != m_pSound_Manager ? m_pSound_Manager->Play_LoopingSound(strSoundFilePath, fVolume) : E_FAIL;
}

// 대표 호출 위치 · MainApp.cpp의 CMainApp::Free
// 관리자가 보유한 반복 재생 채널을 중단한다. 관리자가 준비되기 전의 종료 요청은 건너뛴다.
void CGameInstance::Stop_LoopingSound()
{
	if (nullptr != m_pSound_Manager)
	{
		m_pSound_Manager->Stop_LoopingSound();
	}
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
// 음악 경로·볼륨·반복 여부를 음악 채널 재생으로 전달해 일반 효과음과 구별한다.
HRESULT CGameInstance::Play_Music(const wstring_t& strSoundFilePath, f32_t fVolume, const bool_t bLoop)
{
	return m_pSound_Manager->Play_Music(strSoundFilePath, fVolume, bLoop);
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::~CLevel_Bern
// 사운드 관리자가 추적 중인 음악 재생을 중단한다.
void CGameInstance::Stop_Music()
{
	m_pSound_Manager->Stop_Music();
}

// 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Apply_Audio
// eCategory로 지정한 채널 그룹에 fVolume을 적용해 같은 카테고리의 사운드에 반영한다.
HRESULT CGameInstance::Apply_SoundCategoryVolume(const SOUND_CATEGORY eCategory, const f32_t fVolume)
{
	return m_pSound_Manager->Apply_CategoryVolume(eCategory, fVolume);
}

// 사운드 관리자에서 해당 카테고리에 보관한 현재 볼륨값을 읽는다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CGameInstance::Get_SoundCategoryVolume에 대한 명시적 호출식을 확인하지 못했다.
f32_t CGameInstance::Get_SoundCategoryVolume(const SOUND_CATEGORY eCategory) const
{
	return m_pSound_Manager->Get_CategoryVolume(eCategory);
}

// 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Apply_Audio
// 포커스를 잃었을 때 음소거할지 정하는 정책을 사운드 관리자에게 전달한다.
void CGameInstance::Set_SoundMuteOnFocusLoss(const bool_t bMute)
{
	m_pSound_Manager->Set_MuteOnFocusLoss(bMute);
}
#endif

NS_BEGIN(Engine)
// 호출 위치 · Client.cpp의 wWinMain
// strTimerTag로 지정한 시계의 마지막 경과 초를 읽는다. 미등록 키에서는 0을 반환한다.
f32_t CGameInstance::Get_TimeDelta(const wstring_t& strTimerTag)
{
	return m_pTimer_Manager->Get_TimeDelta(strTimerTag);
}

// 호출 위치 · Client.cpp의 wWinMain
// strTimerTag를 다음 프레임의 시계 조회 키로 등록한다. 이미 있는 키라면 Timer_Manager가 실패를 반환한다.
HRESULT CGameInstance::Add_Timer(const wstring_t& strTimerTag)
{
	return m_pTimer_Manager->Add_Timer(strTimerTag);
}

// 호출 위치 · Client.cpp의 wWinMain
// strTimerTag에 등록한 시계에서 직전 측정 이후의 경과 초를 갱신한다. 없는 키는 건너뛴다.
void CGameInstance::Update_TimeDelta(const wstring_t& strTimerTag)
{
	m_pTimer_Manager->Update_TimeDelta(strTimerTag);
}

// 대표 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Enter_LoadingLevel
// 새 레벨의 unique_ptr를 관리자에게 넘긴다. iCurrentLevelID는 이번 교체 뒤에 보관할 슬롯 번호이며, 이전 슬롯 정리에는 관리자가 기억한 ID를 쓴다.
HRESULT CGameInstance::Change_Level(uint32_t iCurrentLevelID, unique_ptr<class CLevel> pNewLevel)
{
	return m_pLevel_Manager->Change_Level(iCurrentLevelID, move(pNewLevel));
}

// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Open_SequencerForLevel
// 레벨 관리자가 보관한 현재 슬롯 번호를 복사해 돌려준다. 아직 관리자가 없을 때의 기본값은 0이다.
uint32_t CGameInstance::Get_CurrentLevelID() const
{
	return nullptr == m_pLevel_Manager ? 0u : m_pLevel_Manager->Get_CurrentLevelID();
}

// 대표 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Build_FrameSample
// 관리자가 소유한 활성 레벨을 잠시 사용하기 위한 주소다. Change_Level 또는 엔진 종료 뒤까지 보관할 수 없다.
CLevel* CGameInstance::Get_CurrentLevel()
{
	return m_pLevel_Manager->Get_CurrentLevel();
}

// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
// pPrototype의 단독 소유권을 iLevelIndex 슬롯의 strPrototypeTag로 전달한다. 이미 등록된 태그이면 실패한다.
HRESULT CGameInstance::Add_Prototype(
	uint32_t iLevelIndex, const wstring_t& strPrototypeTag, unique_ptr<class CPrototype> pPrototype)
{
	return m_pPrototype_Manager->Add_Prototype(iLevelIndex, strPrototypeTag, move(pPrototype));
}

// 대표 호출 위치 · Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Ensure_MazeHammerPrototype
// 로더가 준비한 태그·원형 묶음을 한 레벨에 등록한다. Prototype_Manager가 중복과 빈 원형을 검사한 뒤 준비한 항목을 합친다.
HRESULT CGameInstance::Add_Prototypes(
	const uint32_t iLevelIndex, vector<pair<wstring_t, unique_ptr<CPrototype>>>&& prototypes)
{
	return m_pPrototype_Manager->Add_Prototypes(iLevelIndex, std::move(prototypes));
}

// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Ensure_LookAtDummy
// iLevelIndex와 strPrototypeTag로 원형을 골라 pArg를 그 타입의 Clone에 전달한다. 결과의 수명은 반환된 shared_ptr가 보장한다.
shared_ptr<CPrototype> CGameInstance::Clone_Prototype(
	uint32_t iLevelIndex, const wstring_t& strPrototypeTag, void* pArg)
{
	return m_pPrototype_Manager->Clone_Prototype(iLevelIndex, strPrototypeTag, pArg);
}

// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Find_CurrentCamera
// 레벨과 레이어 태그로 목록을 고르고 iIndex번째 등록 객체의 공유 참조를 얻는다. 이 순번은 레이어에서 객체를 제거하면 바뀔 수 있다.
shared_ptr<CGameObject> CGameInstance::Get_GameObject(
	uint32_t iLevelIndex, const wstring_t& strLayerTag, uint32_t iIndex)
{
	return m_pObject_Manager->Get_GameObject(iLevelIndex, strLayerTag, iIndex);
}

// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Register_RuntimeBlockers
// 지정 레벨·레이어의 iIndex번째 객체에서 strComponentTag를 찾는다. 파트 태그를 받는 오버로드는 컨테이너의 해당 자식에서 조회한다.
shared_ptr<CComponent> CGameInstance::Get_Component(
	uint32_t iLevelIndex, const wstring_t& strLayerTag, const wstring_t& strComponentTag, uint32_t iIndex)
{
	return m_pObject_Manager->Get_Component(iLevelIndex, strLayerTag, strComponentTag, iIndex);
}

// 지정 레벨·레이어의 iIndex번째 객체에서 strComponentTag를 찾는다. 파트 태그를 받는 오버로드는 컨테이너의 해당 자식에서 조회한다.
// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Register_RuntimeBlockers는 파트 태그 없는 오버로드를 사용한다. 이 strPartTag 오버로드에 귀속되는 자체 코드의 직접 호출은 확인되지 않았다.
shared_ptr<CComponent> CGameInstance::Get_Component(
	uint32_t iLevelIndex,
	const wstring_t& strLayerTag,
	const wstring_t& strPartTag,
	const wstring_t& strComponentTag,
	uint32_t iIndex)
{
	return m_pObject_Manager->Get_Component(iLevelIndex, strLayerTag, strPartTag, strComponentTag, iIndex);
}

// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
// iPrototypeLevelIndex에서 찾은 원형을 pArg로 복제한 뒤 iLayerLevelIndex의 레이어에 등록한다. 호출자가 요청한 경우 pOutGameObject로 등록 결과를 받는다.
HRESULT CGameInstance::Add_GameObject_to_Layer(
	uint32_t iPrototypeLevelIndex,
	const wstring_t& strPrototypeTag,
	uint32_t iLayerLevelIndex,
	const wstring_t& strLayerTag,
	void* pArg,
	shared_ptr<CGameObject>* pOutGameObject)
{
	return m_pObject_Manager->Add_GameObject_to_Layer(
		iPrototypeLevelIndex,
		strPrototypeTag,
		iLayerLevelIndex,
		strLayerTag,
		pArg,
		pOutGameObject);
}

// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Release
// pGameObject와 일치하는 객체를 지정 레벨·레이어의 소유 목록과 갱신 목록에서 뺀다. 다른 shared_ptr가 있으면 객체는 계속 살아 있다.
HRESULT CGameInstance::Remove_GameObject_from_Layer(
	uint32_t iLevelIndex, const wstring_t& strLayerTag, const shared_ptr<CGameObject>& pGameObject)
{
	return m_pObject_Manager->Remove_GameObject_from_Layer(iLevelIndex, strLayerTag, pGameObject);
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update_Late
// eRenderGroupID에 맞는 이번 프레임 큐로 pRenderObject의 참조를 옮긴다. 실제 그리기는 렌더러가 그룹을 소비할 때 수행한다.
HRESULT CGameInstance::Add_RenderObject(RENDERGROUP eRenderGroupID, shared_ptr<CGameObject> pRenderObject)
{
	return m_pRenderer->Add_RenderObject(eRenderGroupID, std::move(pRenderObject));
}

// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create
// 레벨이 소유한 scene을 GPU 가시성 준비 대상에 등록한다. 렌더러의 약한 참조가 레벨 언로드를 지연시키지 않는다.
void CGameInstance::Register_GpuSceneVisibility(const shared_ptr<CGpuSceneVisibility>& scene)
{
	if (m_pRenderer)
	{
		m_pRenderer->Register_GpuSceneVisibility(scene);
	}
}

// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::~CMapGpuScene
// scene의 주소로 등록 항목을 해제한다. 렌더러가 이미 종료된 경우에는 건너뛴다.
void CGameInstance::Unregister_GpuSceneVisibility(const CGpuSceneVisibility* scene)
{
	if (m_pRenderer)
	{
		m_pRenderer->Unregister_GpuSceneVisibility(scene);
	}
}

// 호출 위치 · CharacterPortraitRenderer.cpp의 CCharacterPortraitRenderer::Render
// 목적지 뷰와 초상화 카메라 행렬, 피사체를 그릴 콜백을 한 요청으로 묶어 렌더러가 Draw에서 소비하도록 넘긴다.
HRESULT CGameInstance::Request_Portrait(
	ComPtr<ID3D11RenderTargetView> pDestination,
	uint32_t iWidth,
	uint32_t iHeight,
	const float4x4_t& ViewMatrix,
	const float4x4_t& ProjMatrix,
	function<HRESULT()> DrawSubject,
	function<HRESULT(RENDERGROUP, ID3D11BlendState*)> DrawForward)
{
	// 판단 1. 목적지 뷰와 초상화 카메라 행렬, 피사체를 그릴 콜백을 한 요청으로 묶어 렌더러가 Draw에서 소비하도록 넘긴다.
	if (nullptr == m_pRenderer)
	{
		return E_FAIL;
	}

	CRenderer::PORTRAIT_REQUEST Request{};
	Request.pDestination = std::move(pDestination);
	Request.iWidth = iWidth;
	Request.iHeight = iHeight;
	Request.ViewMatrix = ViewMatrix;
	Request.ProjMatrix = ProjMatrix;
	Request.DrawSubject = std::move(DrawSubject);
	Request.DrawForward = std::move(DrawForward);

	return m_pRenderer->Request_Portrait(std::move(Request));
}

// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Submit_FinalCamera
// 후속 화면 효과가 샘플링할 장면 색 복사를 이번 프레임에 예약한다. 여기서는 GPU 복사를 실행하지 않는다.
void CGameInstance::Request_SceneColorSnapshot()
{
	if (m_pRenderer)
	{
		m_pRenderer->Request_SceneColorSnapshot();
	}
}

// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_RenderGroups
// 이번 장면에서 환경 합성을 대체했다는 플래그를 렌더러에 기록한다. 후속 패스가 이 상태를 조회한다.
void CGameInstance::Request_SceneEnvironmentReplacement()
{
	if (m_pRenderer)
	{
		m_pRenderer->Request_SceneEnvironmentReplacement();
	}
}

// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Submit_FinalCamera
// 이번 렌더 흐름에서 환경 합성 대체가 요청됐는지 읽는다. 렌더러가 없을 때도 false다.
bool_t CGameInstance::Is_SceneEnvironmentReplaced() const
{
	return m_pRenderer && m_pRenderer->Is_SceneEnvironmentReplaced();
}

// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase
// 이미 그린 장면 색을 다시 복사하도록 렌더러에 요청한다. 렌더러가 없거나 복사가 실패하면 호출자에게 실패를 전달한다.
HRESULT CGameInstance::Refresh_SceneColorSnapshot()
{
	return m_pRenderer ? m_pRenderer->Refresh_SceneColorSnapshot() : E_FAIL;
}

// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Bind_BloomInputs
// 렌더러가 실제 사용 중인 후처리 품질 설정의 사본을 반환한다. 호출자는 이를 편집 후보나 비교 기준으로 보관할 수 있다.
RENDER_QUALITY_SETTINGS CGameInstance::Get_RenderQualitySettings() const
{
	return m_pRenderer->Get_RenderQualitySettings();
}

// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Should_CullStaticIntact
// 현재 맵의 가림·거리 판정 설정을 값으로 복사한다. 아직 렌더러가 없으면 구조체의 초기값을 반환한다.
MAP_VISIBILITY_SETTINGS CGameInstance::Get_MapVisibilitySettings() const
{
	return m_pRenderer ? m_pRenderer->Get_MapVisibilitySettings() : MAP_VISIBILITY_SETTINGS{};
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Culling
// settings를 다음 가시성 판정에 적용할 수 있는지 렌더러가 확인한다. 장치 부재나 검증 실패를 HRESULT로 전달한다.
HRESULT CGameInstance::Apply_MapVisibilitySettings(const MAP_VISIBILITY_SETTINGS& settings)
{
	return m_pRenderer ? m_pRenderer->Apply_MapVisibilitySettings(settings) : E_FAIL;
}

// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Step
// 가시성·LOD 등 현재 렌더 최적화 설정을 복사한다. 반환값을 수정해도 렌더러의 활성 설정은 바뀌지 않는다.
RENDER_OPTIMIZATION_SETTINGS CGameInstance::Get_RenderOptimizationSettings() const
{
	return m_pRenderer ? m_pRenderer->Get_RenderOptimizationSettings() : RENDER_OPTIMIZATION_SETTINGS{};
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Culling
// settings의 최적화 옵션을 렌더러에 전달한다. 프레임 간 재사용하던 컬링 상태의 무효화는 렌더러가 맡는다.
HRESULT CGameInstance::Apply_RenderOptimizationSettings(const RENDER_OPTIMIZATION_SETTINGS& settings)
{
	return m_pRenderer ? m_pRenderer->Apply_RenderOptimizationSettings(settings) : E_FAIL;
}

// 텍스처 생성 경로가 참고할 현재 최소 밉 수준을 반환한다. 렌더러 준비 전에는 0을 쓴다.
// 호출 위치 · Shader.cpp의 CShader::Begin
uint32_t CGameInstance::Get_TextureMinMip() const
{
	return m_pRenderer ? m_pRenderer->Get_RenderQualitySettings().iTextureMinMip : 0u;
}

// Settings를 렌더러에 보내 후처리 설정과 필요한 GPU 자원을 준비하도록 한다. 결과 코드는 호출자가 새 설정을 공개할지 판단하는 데 사용한다.
// 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Apply_CameraRegionEnvironment, RenderingProfileService.cpp의 CRenderingProfileService::Apply_GlobalQuality.
HRESULT CGameInstance::Apply_RenderQualitySettings(const RENDER_QUALITY_SETTINGS& Settings)
{
	return m_pRenderer->Apply_RenderQualitySettings(Settings);
}

// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Try_GetStaticShadowRevision
// 원본 재질 경로와 디버그 표시 등 현재 재질 옵션을 값으로 돌려준다.
MATERIAL_RENDER_SETTINGS CGameInstance::Get_MaterialRenderSettings() const
{
	return m_pRenderer->Get_MaterialRenderSettings();
}

// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update_RestorationPreview
// settings의 재질 경로·비교 설정을 렌더러에서 검사하고 적용한 결과를 돌려준다.
HRESULT CGameInstance::Apply_MaterialRenderSettings(const MATERIAL_RENDER_SETTINGS& settings)
{
	return m_pRenderer->Apply_MaterialRenderSettings(settings);
}

// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Sample_Context
// 현재 프레임에 쓰는 높이 안개 설정의 사본을 반환한다. 화면 패스의 상수 바인딩은 별도 단계다.
HEIGHT_FOG_SETTINGS CGameInstance::Get_HeightFogSettings() const
{
	return m_pRenderer->Get_HeightFogSettings();
}

// Settings를 렌더러에 전달해 안개 수치 검증과 활성값 교체 결과를 호출자에게 돌려준다.
// 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Apply_CameraRegionEnvironment, RenderingProfileService.cpp의 CRenderingProfileService::Commit_Resolved.
HRESULT CGameInstance::Apply_HeightFog(const HEIGHT_FOG_SETTINGS& Settings)
{
	return m_pRenderer->Apply_HeightFog(Settings);
}

// 현재 렌더러의 안개 설정과 표시 시계를 해당 패스의 shader에 연결하고 바인딩 결과를 반환한다.
// 호출 위치 · MapAssetRenderUtils.cpp의 CMapAssetRenderUtils::Bind_SourceCharacterForwardLights, MapAssetRenderUtils.cpp의 CMapAssetRenderUtils::Bind_Material.
HRESULT CGameInstance::Bind_HeightFog(CShader* shader) const
{
	return m_pRenderer->Bind_HeightFog(shader);
}

// 호출 위치 · Effect_DocumentRenderer_MaterialBinding.cpp의 CEffectDocumentRenderer::Bind_MaterialInputs
// 현재 장면의 색 보정 설정을 전달받은 shader에 바인딩하고 바인딩 실패를 호출한 패스에 돌려준다.
HRESULT CGameInstance::Bind_ActiveSceneColorTransform(CShader* shader) const
{
	return m_pRenderer ? m_pRenderer->Bind_ActiveSceneColorTransform(shader) : E_FAIL;
}

// cubePath와 색·회전·강도를 바탕으로 outState에 교체 후보를 준비한다. 활성 환경 반영은 Commit_RenderEnvironment를 호출할 때 이루어진다.
// 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Commit_Resolved.
HRESULT CGameInstance::Stage_RenderEnvironment(
	const wstring_t& cubePath,
	const float4_t& color,
	const float4_t& rotationIntensity,
	RENDER_ENVIRONMENT_STATE& outState,
	bool_t forceReload) const
{
	return m_pRenderer ? m_pRenderer->Stage_RenderEnvironment(cubePath, color, rotationIntensity, outState, forceReload)
					   : E_FAIL;
}

// 준비된 환경의 큐브맵 참조와 색·회전·강도를 렌더러의 현재 상태로 교체한다.
// 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Commit_Resolved, RenderingProfileService.cpp의 CRenderingProfileService::Restore_ExperimentPreview.
void CGameInstance::Commit_RenderEnvironment(const RENDER_ENVIRONMENT_STATE& state)
{
	if (m_pRenderer)
	{
		m_pRenderer->Commit_RenderEnvironment(state);
	}
}

// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Sample_Context
// 활성 환경의 큐브맵 참조와 파라미터를 묶어 값으로 돌려준다. 상태를 보관한 쪽도 해당 GPU 자원의 수명을 공유한다.
RENDER_ENVIRONMENT_STATE CGameInstance::Get_RenderEnvironment() const
{
	return m_pRenderer ? m_pRenderer->Get_RenderEnvironment() : RENDER_ENVIRONMENT_STATE{};
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Submit_CombatColliderDebug
// 디버그 패스에서 그릴 pDebugComponent의 공유 참조를 렌더 큐에 등록한다.
HRESULT CGameInstance::Add_DebugComponent(shared_ptr<CComponent> pDebugComponent)
{
	return m_pRenderer->Add_DebugComponent(pDebugComponent);
}

// 대표 호출 위치 · Camera.cpp의 CCamera::Update_PipeLine
// eType에 대응하는 파이프라인 행렬을 갱신한다. 역행렬과 카메라 위치를 다시 계산하는 시점은 Refresh_CameraState가 정한다.
void CGameInstance::Set_Transform(D3DTS eType, fmatrix_t TransformMatrix)
{
	m_pPipeLine->Set_Transform(eType, TransformMatrix);
}

// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection
// 파이프라인이 마지막 카메라 갱신에서 계산한 월드 위치를 가져온다.
const float4_t* CGameInstance::Get_CamPosition()
{
	return m_pPipeLine->Get_CamPosition();
}

// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Capture_ViewPose
// eType으로 선택한 파이프라인 행렬을 차용한다. 프레임 뒤에도 행렬값을 유지할 소비자는 자기 저장소로 복사한다.
const float4x4_t* CGameInstance::Get_Transform(D3DTS eType)
{
	return m_pPipeLine->Get_Transform(eType);
}

// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Capture_ViewPose
// 파이프라인이 갱신한 eType의 역행렬 주소를 반환한다. 카메라 갱신 때 같은 저장소의 값이 바뀐다.
const float4x4_t* CGameInstance::Get_InverseTransform(D3DTS eType)
{
	return m_pPipeLine->Get_InverseTransform(eType);
}

// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Bind_WaterShaderResources
// 현재 카메라의 월드 위치를 pShader의 pConstantName에 바인딩한다.
HRESULT CGameInstance::Bind_CamPosition(shared_ptr<class CShader> pShader, const char_t* pConstantName)
{
	return m_pPipeLine->Bind_CamPos_ShaderResource(pShader, pConstantName);
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Bind_ShaderResources
// eType으로 선택한 현재 행렬을 pConstantName이 가리키는 셰이더 상수에 바인딩한다.
HRESULT CGameInstance::Bind_Transform(shared_ptr<class CShader> pShader, const char_t* pConstantName, D3DTS eType)
{
	return m_pPipeLine->Bind_ShaderResource(pShader, pConstantName, eType);
}

// eType의 역행렬을 pShader의 pConstantName에 전달해 화면 위치 복원 등 역변환을 수행하는 패스에서 읽게 한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CGameInstance::Bind_InverseTransform에 대한 명시적 호출식을 확인하지 못했다.
HRESULT CGameInstance::Bind_InverseTransform(
	shared_ptr<class CShader> pShader, const char_t* pConstantName, D3DTS eType)
{
	return m_pPipeLine->Bind_Inverse_ShaderResource(pShader, pConstantName, eType);
}

// LightDesc가 설명하는 장면 광원을 Light_Manager에 등록해 이후 조명 패스에서 사용할 수 있게 한다.
// 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Apply_CameraRegionEnvironment, RenderingProfileService.cpp의 CRenderingProfileService::Commit_Resolved.
HRESULT CGameInstance::Add_Light(const LIGHT_DESC& LightDesc)
{
	return m_pLight_Manager->Add_Light(LightDesc);
}
NS_END

// 대표 호출 위치 · Effect_DocumentRenderer_MaterialBinding.cpp의 CEffectDocumentRenderer::Bind_MaterialInputs
// 광원 관리자가 소유한 장면 광원 목록을 읽기 전용으로 빌린다. 장면 광원 변경을 넘겨 보관할 스냅샷은 호출자가 복사한다.
const vector<LIGHT_DESC>& CGameInstance::Get_SceneLights() const
{
	return m_pLight_Manager->Get_SceneLights();
}

NS_BEGIN(Engine)
// 호출 위치 · Renderer.cpp의 CRenderer::Render_Lights
// 현재 패스의 shader와 사각형 버퍼에 그림자 사용 여부·광원 수신 대상·원본 light mask 정책을 전달해 조명을 제출한다.
HRESULT CGameInstance::Render_Lights(
	shared_ptr<class CShader> pShader,
	shared_ptr<class CVIBuffer_Rect> pVIBuffer,
	bool_t bEnableSceneDirectionalShadow,
	LIGHT_RECEIVER ePassReceiver,
	bool_t bSourceLightMask)
{
	return m_pLight_Manager
		->Render_Lights(pShader, pVIBuffer, bEnableSceneDirectionalShadow, ePassReceiver, bSourceLightMask);
}

// 호출 위치 · ClientStartupResources.cpp의 ClientStartupResources::Ready_Fonts
// 폰트 파일을 strFontTag로 등록해 이후 Draw_Text와 Measure_Text가 같은 폰트를 찾을 수 있게 한다.
HRESULT CGameInstance::Add_Font(const wstring& strFontTag, const tchar_t* pFontFilePath)
{
	return m_pFont_Manager->Add_Font(strFontTag, pFontFilePath);
}

// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Draw_Label
// strFontTag로 고른 폰트에 텍스트와 화면 위치·기준점·회전·배율을 전달한다.
void CGameInstance::Draw_Text(
	const wstring& strFontTag,
	const tchar_t* pText,
	const float2_t& vPosition,
	fvector_t vColor,
	f32_t fRotation,
	const float2_t& vOrigin,
	f32_t fScale)
{
	return m_pFont_Manager->Draw(strFontTag, pText, vPosition, vColor, fRotation, vOrigin, fScale);
}

// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Draw_Label
// strFontTag에 대응하는 폰트에서 문자열의 가로·세로 크기를 조회해 UI 배치에 사용한다.
float2_t CGameInstance::Measure_Text(const wstring& strFontTag, const tchar_t* pText)
{
	return m_pFont_Manager->Measure(strFontTag, pText);
}

// 화면 픽셀 단위 사각형을 글꼴의 제외 영역으로 설정한다. Font_Manager가 해당 영역과 겹치는 문자열 제출을 판단한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CGameInstance::Set_TextClipOutRect에 대한 명시적 호출식을 확인하지 못했다.
void CGameInstance::Set_TextClipOutRect(f32_t fX, f32_t fY, f32_t fWidth, f32_t fHeight)
{
	m_pFont_Manager->Set_ClipOutRect(fX, fY, fWidth, fHeight);
}

// 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Render_Text
// 기존 제외 영역에 가려질 사각형을 더해 여러 UI 창 아래의 텍스트가 표시되지 않게 한다.
void CGameInstance::Add_TextClipOutRect(const f32_t fX, const f32_t fY, const f32_t fWidth, const f32_t fHeight)
{
	m_pFont_Manager->Add_ClipOutRect(fX, fY, fWidth, fHeight);
}

// 대표 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Render_Text
// 이전 UI가 설정한 텍스트 제외 영역들을 제거해 이후 그리기에 남지 않게 한다.
void CGameInstance::Clear_TextClipOutRect()
{
	m_pFont_Manager->Clear_ClipOutRect();
}

// 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Render_Text
// 텍스트를 표시할 수 있는 화면 사각형을 Font_Manager에 전달해 이후 문자열 제출에 적용한다.
void CGameInstance::Set_TextClipInRect(const f32_t fX, const f32_t fY, const f32_t fWidth, const f32_t fHeight)
{
	m_pFont_Manager->Set_ClipInRect(fX, fY, fWidth, fHeight);
}

// 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Render_Text
// 텍스트 표시 허용 사각형을 해제해 뒤따르는 UI가 이전 창의 배치 제한을 물려받지 않게 한다.
void CGameInstance::Clear_TextClipInRect()
{
	m_pFont_Manager->Clear_ClipInRect();
}

// 호출 위치 · Renderer.cpp의 CRenderer::Initialize
// strTargetTag에 픽셀 크기·형식·지우기 색을 지정한 렌더 타깃을 등록한다. 이후 MRT 그룹이 이 태그로 자원을 찾는다.
HRESULT CGameInstance::Add_RenderTarget(
	const wstring_t& strTargetTag,
	uint32_t iWidth,
	uint32_t iHeight,
	DXGI_FORMAT ePixelFormat,
	const float4_t& vClearColor)
{
	return m_pTarget_Manager->Add_RenderTarget(strTargetTag, iWidth, iHeight, ePixelFormat, vClearColor);
}

// 호출 위치 · Renderer.cpp의 CRenderer::Initialize
// strTargetTag로 등록한 타깃을 strMRTTag 그룹에 연결한다. 그룹 자체를 출력에 바인딩하는 시점은 Begin_MRT다.
HRESULT CGameInstance::Add_MRT(const wstring_t& strMRTTag, const wstring_t& strTargetTag)
{
	return m_pTarget_Manager->Add_MRT(strMRTTag, strTargetTag);
}

// 대표 호출 위치 · Renderer.cpp의 CRenderer::Draw
// strMRTTag에 연결한 뷰와 선택한 깊이 뷰를 현재 패스의 출력으로 바인딩한다. 호출자는 성공한 구간을 End_MRT로 닫는다.
HRESULT CGameInstance::Begin_MRT(const wstring_t& strMRTTag, ComPtr<ID3D11DepthStencilView> pDSV)
{
	return m_pTarget_Manager->Begin_MRT(strMRTTag, pDSV);
}

// 대표 호출 위치 · Renderer.cpp의 CRenderer::Draw
// 타깃 관리자에 맡긴 MRT 출력 구간을 끝내고 이전 출력 상태로 돌아간다.
HRESULT CGameInstance::End_MRT()
{
	return m_pTarget_Manager->End_MRT();
}

// 호출 위치 · Renderer.cpp의 CRenderer::Render_Shadow
// 컬러 출력 없이 전달받은 깊이 뷰에 그리는 패스를 시작한다. 성공하면 End_DepthOnly가 이전 출력을 복원한다.
HRESULT CGameInstance::Begin_DepthOnly(ComPtr<ID3D11DepthStencilView> pDSV)
{
	return m_pTarget_Manager->Begin_DepthOnly(pDSV);
}

// 호출 위치 · Renderer.cpp의 CRenderer::Render_Shadow
// 깊이 전용 패스에 진입할 때 보관한 출력 뷰를 복원해 다음 패스에 넘긴다.
HRESULT CGameInstance::End_DepthOnly()
{
	return m_pTarget_Manager->End_DepthOnly();
}

// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Bind_Common
// strTargetTag의 읽기 뷰를 pShader의 pConstantName에 묶어 이전 패스의 출력을 샘플링하게 한다.
HRESULT CGameInstance::Bind_RT_SRV(
	const wstring_t& strTargetTag, shared_ptr<class CShader> pShader, const char_t* pConstantName)
{
	return m_pTarget_Manager->Bind_SRV(strTargetTag, pShader, pConstantName);
}

// 대표 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh
// strTargetTag의 셰이더 리소스 뷰에 대한 COM 참조를 얻는다. 반환된 참조를 보관하는 동안 GPU 뷰도 유지된다.
ComPtr<ID3D11ShaderResourceView> CGameInstance::Get_RT_SRV(const wstring_t& strTargetTag) const
{
	return m_pTarget_Manager->Get_SRV(strTargetTag);
}

// 같은 렌더 스레드에서 자원 목록과 view의 소유 참조를 준비한다. 중간 준비 실패가 기존 UI 목록을 일부만 바꾸지 않게 마지막에 교체한다.
// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_RenderTargetWindow
void CGameInstance::Snapshot_RenderTargetViews(vector<RENDER_TARGET_VIEW>& output) const
{
	vector<RENDER_TARGET_VIEW> views;

	// 판단 1. 같은 렌더 스레드에서 자원 목록과 view의 소유 참조를 준비한다. 중간 준비 실패가 기존 UI 목록을 일부만 바꾸지 않게 마지막에 교체한다.
	if (m_pTarget_Manager)
	{
		m_pTarget_Manager->Append_RenderTargetViews(views);
	}

	if (m_pRenderer)
	{
		m_pRenderer->Append_RenderTargetViews(views);
	}

	// GetResource/GetDesc는 CPU 메타데이터 조회다. 텍스처 픽셀을 복사하거나 GPU 완료를 기다리지 않는다.
	for (RENDER_TARGET_VIEW& view : views)
	{
		if (!view.pSRV)
		{
			continue;
		}

		ComPtr<ID3D11Resource> resource;
		ComPtr<ID3D11Texture2D> texture;
		view.pSRV->GetResource(resource.GetAddressOf());

		if (!resource || FAILED(resource.As(&texture)))
		{
			view.pSRV.Reset();
			continue;
		}

		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
		view.pSRV->GetDesc(&srvDesc);
		view.Width = desc.Width;
		view.Height = desc.Height;
		view.Format = srvDesc.Format;
	}

	output.swap(views);
}

// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Capture_StartingSceneTarget
// strTargetTag로 고른 렌더 타깃의 내용을 호출자가 지정한 pTexture2D로 복사한다.
HRESULT CGameInstance::Copy_RT_Resource(const wstring_t& strTargetTag, ComPtr<ID3D11Texture2D> pTexture2D)
{
	return m_pTarget_Manager->Copy_Resource(strTargetTag, pTexture2D);
}
NS_END

#ifdef _DEBUG

// 검사할 타깃을 화면 어디에 어느 크기로 표시할지 픽셀 좌표와 크기를 해당 디버그 표시 정보에 기록한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CGameInstance::Ready_RT_DebugDesc에 대한 명시적 호출식을 확인하지 못했다.
HRESULT CGameInstance::Ready_RT_DebugDesc(const wstring_t& strTargetTag, f32_t fX, f32_t fY, f32_t fSizeX, f32_t fSizeY)
{
	return m_pTarget_Manager->Ready_DebugDesc(strTargetTag, fX, fY, fSizeX, fSizeY);
}

// strMRTTag에 연결된 타깃들을 지정한 셰이더와 사각형 버퍼로 표시하는 타깃 관리자 경로를 호출한다.
// 호출 위치 · 자체 C++에 Render_MRT 동명 호출이 있으나 CGameInstance::Render_MRT 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
HRESULT CGameInstance::Render_MRT(
	const wstring_t& strMRTTag, shared_ptr<class CShader> pShader, shared_ptr<class CVIBuffer_Rect> pVIBuffer)
{
	return m_pTarget_Manager->Render_MRT(strMRTTag, pShader, pVIBuffer);
}

#endif

NS_BEGIN(Engine)
// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Update_PreviewPlacementInput
// 동기 피킹 경로로 현재 커서 픽셀의 월드 위치를 vOut에 요청한다. 화면 UI의 사각형 선택과는 다른 3D 출력 조회다.
bool_t CGameInstance::Picking(float4_t& vOut)
{
	return m_pPicking->Picking(vOut);
}

// 대표 호출 위치 · GameInstance.cpp의 CGameInstance::Add_Shadow_Light
// 광원의 눈 위치·주목점과 그림자 설정을 Shadow에 전달해 그림자 패스의 뷰·투영을 준비한다.
HRESULT CGameInstance::Apply_Shadow_Light(const SHADOW_LIGHT_DESC& ShadowLightDesc)
{
	return m_pShadow->Apply_Shadow_Light(ShadowLightDesc);
}

// 기존 호출 이름으로 받은 ShadowLightDesc를 Apply_Shadow_Light에 전달해 하나의 그림자 광원 설정을 갱신한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CGameInstance::Add_Shadow_Light에 대한 명시적 호출식을 확인하지 못했다.
HRESULT CGameInstance::Add_Shadow_Light(const SHADOW_LIGHT_DESC& ShadowLightDesc)
{
	return Apply_Shadow_Light(ShadowLightDesc);
}

// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Update_Late
// 현재 그림자 광원의 활성 상태를 읽어 후속 패스가 그림자 입력을 사용할지 결정하게 한다.
bool_t CGameInstance::Is_ShadowLightEnabled() const
{
	return m_pShadow->Is_Enabled();
}
NS_END

// 대표 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Update_ClassShowcaseShadowFocus
// 그림자 관리자가 보관한 현재 광원 설명을 읽기 전용으로 빌린다. 값을 장기간 유지해야 하는 호출자는 사본을 만든다.
const SHADOW_LIGHT_DESC& CGameInstance::Get_ShadowLightDesc() const
{
	return m_pShadow->Get_Desc();
}

NS_BEGIN(Engine)
// 커서 위치의 Target_PickPos 픽셀을 비동기 복사하도록 CPicking에 요청한다. 반환된 요청 번호를 Poll_Picking에 넘기며 0은 요청을 만들지 못한 경우다.
// 호출 위치 · 자체 C++에 Request_Picking 동명 호출이 있으나 CGameInstance::Request_Picking 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
uint64_t CGameInstance::Request_Picking()
{
	return m_pPicking ? m_pPicking->Request_Picking() : 0u;
}

// requestId에 대응하는 복사를 기다리지 않고 확인한다. S_FALSE면 다음 프레임에 다시 조회하고 S_OK일 때만 vOut에서 월드 좌표를 읽는다.
// 호출 위치 · 자체 C++에 Poll_Picking 동명 호출이 있으나 CGameInstance::Poll_Picking 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
HRESULT CGameInstance::Poll_Picking(const uint64_t requestId, float4_t& vOut)
{
	return m_pPicking ? m_pPicking->Poll_Picking(requestId, vOut) : E_ABORT;
}

// 현재 대기 중인 requestId만 취소한다. 이미 다른 커서 요청으로 교체된 경우 새 요청은 유지된다.
// 호출 위치 · 자체 C++에 Cancel_Picking 동명 호출이 있으나 CGameInstance::Cancel_Picking 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
void CGameInstance::Cancel_Picking(const uint64_t requestId)
{
	if (m_pPicking)
	{
		m_pPicking->Cancel_Picking(requestId);
	}
}

// 호출 위치 · Renderer.cpp의 CRenderer::Render_Shadow
// eType으로 지정한 광원 뷰 또는 투영 행렬을 조회해 카메라와 별개인 그림자 공간 계산에 사용한다.
const float4x4_t* CGameInstance::Get_ShadowLightTransform(D3DTS eType) const
{
	return m_pShadow ? m_pShadow->Get_Transform(eType) : nullptr;
}

// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Bind_ShadowShaderResources
// eType 광원 행렬을 pShader의 pConstantName에 연결해 해당 패스가 그림자 공간으로 변환할 수 있게 한다.
HRESULT CGameInstance::Bind_ShadowLight_ShaderResource(
	shared_ptr<class CShader> pShader, const char_t* pConstantName, D3DTS eType)
{
	return m_pShadow->Bind_ShaderResource(pShader, pConstantName, eType);
}

// 호출 위치 · Renderer.cpp의 CRenderer::Render_Lights
// 그림자 광원의 조명용 상수 묶음을 shader에 바인딩해 표면 조명 계산이 동일한 광원 상태를 읽게 한다.
HRESULT CGameInstance::Bind_ShadowLight_LightingResources(shared_ptr<class CShader> pShader)
{
	return m_pShadow->Bind_LightingShaderResources(pShader);
}

// 호출자가 검사할 객체의 월드 행렬을 CFrustum에 넘겨 그 객체의 로컬 좌표에서 사용할 절두체 평면을 갱신한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CGameInstance::Update_Frustum_InLocalSpace에 대한 명시적 호출식을 확인하지 못했다.
void CGameInstance::Update_Frustum_InLocalSpace(fmatrix_t WorldMatrix)
{
	m_pFrustum->Update_InLocalSpace(WorldMatrix);
}

// 월드 좌표의 중심과 fRange를 CFrustum의 현재 월드 평면에 대조하여 렌더 후보의 가시 여부를 반환한다.
// 호출 위치 · MapLightPresentationRuntime.cpp의 CMapLightPresentationRuntime::Submit_Presentation.
bool_t CGameInstance::isIn_Frustum_InWorldSpace(fvector_t vWorldPoint, f32_t fRange)
{
	return m_pFrustum->isIn_Frustum_InWorldSpace(vWorldPoint, fRange);
}

// 마지막 로컬 절두체와 같은 좌표계의 점·여유 반경을 CFrustum에 전달하여 모든 평면의 허용 범위에 들면 true를 반환한다.
// 호출 위치 · 자체 C++에 isIn_Frustum_InLocalSpace 동명 호출이 있으나 CGameInstance::isIn_Frustum_InLocalSpace 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
bool_t CGameInstance::isIn_Frustum_InLocalSpace(fvector_t vLocalPoint, f32_t fRange)
{
	return m_pFrustum->isIn_Frustum_InLocalSpace(vLocalPoint, fRange);
}

// 싱글턴 객체 자체를 마련한다. 장치와 하위 관리자 생성은 창·레벨 설명자를 받는 Initialize_Engine에서 시작한다.
// 호출 위치 · Engine_Macro.h의 DECLARE_SINGLETON(CGameInstance)이 제공하는 Get에서 정적 인스턴스를 처음 요청할 때 생성한다.
CGameInstance::CGameInstance()
{
}
// 싱글턴 수명이 끝날 때 남아 있는 관리자 멤버가 소멸한다. 운영 중 명시적 종료 순서는 Release_Engine에 둔다.
// 호출 위치 · CGameInstance의 Get에서 생성한 함수 정적 인스턴스의 수명이 끝날 때 C++ 런타임이 소멸자를 호출한다.
CGameInstance::~CGameInstance()
{
}
// EngineDesc의 창·픽셀 크기와 레벨 수로 서비스를 구성한다.
// 중간에 실패하면 이미 만든 서비스와 pOutDevice·pOutContext를 함께 비운다.
// 호출 위치 · MainApp.cpp의 CMainApp::Ready_DeviceAndSettings
HRESULT CGameInstance::Initialize_Engine(
	const ENGINE_DESC& EngineDesc, ComPtr<ID3D11Device>& pOutDevice, ComPtr<ID3D11DeviceContext>& pOutContext)
{
	Set_NonInteractiveErrorMode(EngineDesc.bNonInteractiveErrors);
	pOutDevice.Reset();
	pOutContext.Reset();
	// 판단 1. 재초기화 요청은 이전 서비스의 소유권을 먼저 정리한다. 이번 호출에서 새로 만든 장치와 이전 프레임의 서비스가 섞이면 실패 시 되돌릴 범위를 정할 수 없다.
	Release_Engine();

	// 장치와 출력 타깃이 처음 사용할 창의 픽셀 크기
	m_vViewportDesc = float2_t(EngineDesc.iWinSizeX, EngineDesc.iWinSizeY);

	m_pGraphic_Device = CGraphic_Device::Create(
		EngineDesc.hWnd,
		EngineDesc.eWinMode,
		EngineDesc.eDriverType,
		EngineDesc.iWinSizeX,
		EngineDesc.iWinSizeY,
		pOutDevice,
		pOutContext);

	// 판단 1-1. 그래픽 장치가 없으면 이후 렌더 타깃·폰트가 사용할 장치 문맥도 없다. 출력 COM 포인터를 포함해 초기화를 되돌린다.
	if (nullptr == m_pGraphic_Device)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pInput_Device = CInput_Device::Create(EngineDesc.hInstance, EngineDesc.hWnd);

	if (nullptr == m_pInput_Device)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

#ifdef _WIN64
	m_pSound_Manager = CSound_Manager::Create();
	if (nullptr == m_pSound_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}
#endif

	m_pTarget_Manager = CTarget_Manager::Create(pOutDevice, pOutContext);

	if (nullptr == m_pTarget_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pRenderer = CRenderer::Create(pOutDevice, pOutContext);

	if (nullptr == m_pRenderer)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pTimer_Manager = CTimer_Manager::Create();

	if (nullptr == m_pTimer_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	// 판단 2. 원형 목록과 실행 객체 목록은 같은 레벨 수로 만든다. 한쪽만 성공한 레벨에 객체를 등록하지 않도록 실패를 공통 정리 경로에 넘긴다.
	m_pPrototype_Manager = CPrototype_Manager::Create(EngineDesc.iNumLevels);

	if (nullptr == m_pPrototype_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pObject_Manager = CObject_Manager::Create(EngineDesc.iNumLevels);

	if (nullptr == m_pObject_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pLevel_Manager = CLevel_Manager::Create();

	if (nullptr == m_pLevel_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pPipeLine = CPipeLine::Create();

	if (nullptr == m_pPipeLine)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pLight_Manager = CLight_Manager::Create();

	if (nullptr == m_pLight_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pFont_Manager = CFont_Manager::Create(pOutDevice, pOutContext);

	if (nullptr == m_pFont_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pPicking = CPicking::Create(pOutDevice, pOutContext, EngineDesc.hWnd);

	if (nullptr == m_pPicking)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pShadow = CShadow::Create();

	if (nullptr == m_pShadow)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pFrustum = CFrustum::Create();

	if (nullptr == m_pFrustum)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pPhysics_Manager = CPhysics_Manager::Create(EngineDesc.iNumLevels);

	if (nullptr == m_pPhysics_Manager)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	m_pProfiler = CProfiler::Create(pOutDevice, pOutContext);

	if (nullptr == m_pProfiler)
	{
		return Rollback_Initialization(pOutDevice, pOutContext);
	}

	return S_OK;
}
// 대표 호출 위치 · GameInstance.cpp의 CGameInstance::Initialize_Engine
// 활성 레벨부터 해제해 소멸자와 로딩 작업이 아직 살아 있는 파이프라인·렌더러를 사용할 수 있게 한 뒤 엔진 서비스의 소유 참조를 정리한다.
void CGameInstance::Release_Engine()
{
	/* Level 소멸자가 카메라를 복원하고 Loading worker를 합류시킬 때 필요한 Pipeline·Renderer를 먼저 해제하지 않는다. */
	m_pLevel_Manager.reset();
	m_pProfiler.reset();
	m_pFrustum.reset();
	m_pShadow.reset();
	m_pPicking.reset();
	m_pTarget_Manager.reset();
	m_pFont_Manager.reset();
	m_pLight_Manager.reset();
	m_pPipeLine.reset();
	m_pRenderer.reset();
	m_pObject_Manager.reset();
	m_pPhysics_Manager.reset();
	m_pPrototype_Manager.reset();
	m_pTimer_Manager.reset();
#ifdef _WIN64
	m_pSound_Manager.reset();
#endif
	m_pInput_Device.reset();

	// 판단 1. 활성 레벨부터 해제해 소멸자와 로딩 작업이 아직 살아 있는 파이프라인·렌더러를 사용할 수 있게 한 뒤 엔진 서비스의 소유 참조를 정리한다.
	if (nullptr != m_pGraphic_Device)
	{
		m_pGraphic_Device->Shutdown();
	}

	m_pGraphic_Device.reset();
}
NS_END
