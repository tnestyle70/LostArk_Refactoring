#include "EstherCutinPresentationService.h"
#include "Client_StdDefines.h"
#include "ActorCatalog.h"
#include "CombatHUDViewModel.h"
#include "GameInstance.h"
#include "UILayoutRuntime.h"
#include "UITextureCache.h"
#include <cstdio>

static constexpr const char_t* CUTIN_SLOT_ID = "Esther_Cutin";
/* A stalled frame (loader hitch, window drag) must not skip movie frames. */
static constexpr f32_t CUTIN_MAX_STEP_SECONDS = 0.1f;

static mutex g_PreloadMutex;
// worker가 올린 SRV가 있을 때만 메인 프레임에서 mutex와 staging 목록을 연다.
static atomic<bool> g_HasPendingFrames = false;
static set<string> g_PreloadedArchetypes;
static vector<pair<string, ComPtr<ID3D11ShaderResourceView>>> g_PendingFrames;

// 대표 호출 위치 · CEstherCutinPresentationService::Preload_Frames (movie에 pActor->cutinMovie 전달)
static void BuildFramePaths(const Client::NPC_ACTOR_ENTRY::CUTIN_MOVIE& movie, vector<string>& outFrames)
{
	// 판단 1. 출력 outFrames의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	outFrames.clear();
	outFrames.reserve(movie.frameCount);
	char_t szFrame[512] = {};

	for (uint32_t i = 0; i < movie.frameCount; ++i)
	{
		(void)sprintf_s(szFrame, "%s_%03u.dds", movie.framePrefix.c_str(), i);
		outFrames.emplace_back(szFrame);
	}
}

NS_BEGIN(Client)
// 에스더 컷인 레이아웃을 준비하고 초기 생성 시 컷인 슬롯을 숨긴다.
// 생성 위치 · CRaidHUDPresenter::Initialize_WorldAndEsther(RaidHUDPresenter.cpp)에서 이 형식의 소유 객체를 생성한다.
CEstherCutinPresentationService::CEstherCutinPresentationService(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	m_pView = std::make_unique<CUILayoutRuntime>(
		pDevice,
		pContext,
		ETOUI(LEVEL::STATIC),
		TEXT("Layer_UI"),
		L"UI/Esther/EstherCutin.json");
	/* The authored layer is a transparent placeholder, but the slot still stays
	hidden until a strike so an idle sprite isn't drawn every frame. */
	m_pView->Set_SlotVisible(CUTIN_SLOT_ID, false);
}

CEstherCutinPresentationService::~CEstherCutinPresentationService() = default;

// 컷인이 재생 중이거나 새 요청 세대·준비 프레임이 있는지 확인해 다음 프레임 갱신 필요 여부를 정한다.
bool CEstherCutinPresentationService::Needs_FrameUpdate() const
{
	return m_isActive || CCombatHUDViewModel::Get().Get_EstherCutinRequest().iGeneration != m_iConsumedGeneration ||
		   g_HasPendingFrames.load(std::memory_order_acquire);
}

// m_pView가 null인 경우 이 단계에서 반환한다.
void CEstherCutinPresentationService::Update(f32_t fTimeDelta)
{
	if (nullptr == m_pView)
	{
		return;
	}

	if (g_HasPendingFrames.load(std::memory_order_acquire))
	{
		Adopt_PreloadedFrames();
	}

	const HUD_ESTHER_CUTIN_REQUEST& request = CCombatHUDViewModel::Get().Get_EstherCutinRequest();

	// 판단 1. 같은 세대의 요청을 여러 프레임에서 다시 소비하면 같은 연출이 반복될 수 있다. 직전에 소비한 세대와 비교한다.
	if (request.iGeneration != m_iConsumedGeneration)
	{
		m_iConsumedGeneration = request.iGeneration;
		End();

		if (0u != request.iGeneration)
		{
			Begin(request.strArchetypeId);
		}
	}

	if (!m_isActive)
	{
		return;
	}

	if (CGameInstance::Get().Get_CurrentLevelID() != m_iActiveLevelIndex)
	{
		End();
		return;
	}

	const f32_t fStep = std::clamp(fTimeDelta, 0.f, CUTIN_MAX_STEP_SECONDS);

	m_fElapsedSeconds += fStep;

	if (!m_isShowing)
	{
		if (m_fElapsedSeconds < m_fDelaySeconds)
		{
			return;
		}

		Show();
	}

	m_pView->Update(fStep);

	if (m_fElapsedSeconds >= m_fDelaySeconds + m_fDurationSeconds)
	{
		End();
	}
}

// 입력 pDevice와 frame를 CUITextureCache::Load_Texture에 전달한다.
size_t CEstherCutinPresentationService::Preload_Frames(ID3D11Device* pDevice, const string& archetypeId)
{
	const NPC_ACTOR_ENTRY* pActor = CActorCatalog::Find_Npc(archetypeId);

	if (nullptr == pDevice || nullptr == pActor || 0u == pActor->cutinMovie.frameCount)
	{
		return 0u;
	}

	{
		lock_guard<mutex> lock(g_PreloadMutex);

		// 판단 1. g_PreloadedArchetypes의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 호출자에게 0u를 반환한다.
		if (!g_PreloadedArchetypes.insert(archetypeId).second)
		{
			return 0u;
		}
	}
	vector<string> frames;

	BuildFramePaths(pActor->cutinMovie, frames);
	vector<pair<string, ComPtr<ID3D11ShaderResourceView>>> loaded;
	loaded.reserve(frames.size());

	// 판단 2. loaded에 넣을 값은 frames의 각 항목에서 가져온다.
	for (string& frame : frames)
	{
		ComPtr<ID3D11ShaderResourceView> pSRV = CUITextureCache::Load_Texture(pDevice, frame);

		if (nullptr != pSRV)
		{
			loaded.emplace_back(std::move(frame), std::move(pSRV));
		}
	}

	const size_t count = loaded.size();
	lock_guard<mutex> lock(g_PreloadMutex);
	std::move(loaded.begin(), loaded.end(), std::back_inserter(g_PendingFrames));

	if (count)
	{
		g_HasPendingFrames.store(true, std::memory_order_release);
	}

	return count;
}

// true 값을 m_isActive에 기록한다. movie.fps 값을 m_fFps에 대응시켜 기록한다.
void CEstherCutinPresentationService::Begin(const string& archetypeId)
{
	const NPC_ACTOR_ENTRY* pActor = CActorCatalog::Find_Npc(archetypeId);

	if (nullptr == pActor || 0u == pActor->cutinMovie.frameCount || pActor->cutinMovie.fps <= 0.f)
	{
		return;
	}

	const NPC_ACTOR_ENTRY::CUTIN_MOVIE& movie = pActor->cutinMovie;

	BuildFramePaths(movie, m_Frames);
	m_fFps = movie.fps;
	m_iActiveLevelIndex = CGameInstance::Get().Get_CurrentLevelID();
	m_fDelaySeconds = static_cast<f32_t>(movie.delayMs) / 1000.f;
	m_fDurationSeconds = static_cast<f32_t>(movie.frameCount) / movie.fps;
	m_fElapsedSeconds = 0.f;
	m_isActive = true;
	m_isShowing = false;

	if (0.f == m_fDelaySeconds)
	{
		Show();
	}
}

// true 값을 m_isShowing에 기록한다. m_pView에 Set_SlotAnimation를 전달한다. 이 단계에 사용하는 인자는 CUTIN_SLOT_ID, m_Frames, m_fFps이다.
void CEstherCutinPresentationService::Show()
{
	m_pView->Set_SlotAnimation(CUTIN_SLOT_ID, m_Frames, m_fFps, false);
	m_pView->Set_SlotVisible(CUTIN_SLOT_ID, true);
	m_isShowing = true;
}

void CEstherCutinPresentationService::End()
{
	// 판단 1. m_isActive 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_isActive에 기록한다. 0.f 값을 m_fFps에 대응시켜 기록한다.
	if (!m_isActive)
	{
		return;
	}

	if (m_isShowing)
	{
		m_pView->Set_SlotVisible(CUTIN_SLOT_ID, false);
		/* Drop the frame list so the slot falls back to its transparent placeholder;
		the texture cache keeps the DDS frames resident for the next strike. */
		m_pView->Set_SlotAnimation(CUTIN_SLOT_ID, {}, 0.f, false);
	}

	m_Frames.clear();
	m_fFps = 0.f;
	m_fDelaySeconds = 0.f;
	m_fDurationSeconds = 0.f;
	m_fElapsedSeconds = 0.f;
	m_isActive = false;
	m_isShowing = false;
}

// 미리 읽은 컷인 프레임의 ID와 D3D 셰이더 리소스 뷰를 준비 목록에서 실제 재생 뷰로 인계받는다.
void CEstherCutinPresentationService::Adopt_PreloadedFrames()
{
	vector<pair<string, ComPtr<ID3D11ShaderResourceView>>> pending;
	{
		lock_guard<mutex> lock(g_PreloadMutex);
		pending.swap(g_PendingFrames);
		g_HasPendingFrames.store(false, std::memory_order_relaxed);
	}

	for (auto& [path, pSRV] : pending)
	{
		m_pView->Adopt_Texture(path, std::move(pSRV));
	}
}

NS_END

// pActor가 null인 경우 또는 0u 값이 pActor->cutinMovie.frameCount와 같은 경우 false를 반환한다. 입력 archetypeId를 CActorCatalog::Find_Npc에 전달한다.
#ifdef _DEBUG
NS_BEGIN(Client)

bool_t CEstherCutinPresentationService::Debug_Preview(const string& archetypeId)
{
	const NPC_ACTOR_ENTRY* pActor = CActorCatalog::Find_Npc(archetypeId);

	if (nullptr == pActor || 0u == pActor->cutinMovie.frameCount)
	{
		return false;
	}

	CCombatHUDViewModel::Get().Apply_EstherCutinAction(archetypeId);

	return true;
}

NS_END
#endif
