#include "Loading_Character.h"
#include "Loading_CharacterPrototype.h"
#include "Network/PacketType.h"
#include "ActorCatalog.h"
#include "Loading.h"
#include "CharacterCatalog.h"
#include "CharacterSpec.h"
#include "Loading_EffectCatalog.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Prototype.h"

NS_BEGIN(Client)

// Begin_AsyncPreparation이 시작한 캐릭터 자원 준비 한 건의 상태다. 준비 묶음, 취소·완료 플래그와 결정을 기다리는 동기화 객체를 함께 보관한다.
struct CLoading_Character::ASYNC_PREPARATION final : public CLoading::IModelProgress
{
	static bool Is_Expired(const weak_ptr<ASYNC_PREPARATION>& entry)
	{
		return entry.expired();
	}

	void Update_Progress(size_t done, size_t total, const string& asset) override
	{
		scoped_lock lock{Mutex};
		Status = "Preparing class models " + to_string(done) + "/" + to_string(total) + " | " + asset;
	}

	void Run(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	mutex Mutex;
	condition_variable Decision;
	atomic_bool Cancelled{false};
	atomic_bool Completed{false};
	CLoading::CBatch Batch;
	atomic<HANDLE> WorkerHandle{nullptr};
	atomic<ULONGLONG> TransitionCancelTick{0u};
	bool ReadyForCommit = false;
	bool CommitDecided = false;
	uint32_t Level = 0u;
	uint64_t Generation = 0u;
	CHARACTER_CLASS_ID CharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	PREPARED_MODELS Models;
	shared_ptr<const AUTHORING_INPUT> Authoring;
	shared_ptr<const PREPARED_PRESENTATION> Presentation;
	HRESULT Result = E_PENDING;
	string Status;
};

mutex CLoading_Character::s_CharacterAssetMutex;
unordered_map<uint32_t, unordered_map<uint8_t, shared_ptr<const CLoading_Character::PREPARED_PRESENTATION>>>
	CLoading_Character::s_ReadyClassesByLevel;
unordered_map<uint32_t, uint64_t> CLoading_Character::s_ClassLevelGenerations;

mutex CLoading_Character::s_AsyncJobsMutex;
vector<weak_ptr<CLoading_Character::ASYNC_PREPARATION>> CLoading_Character::s_AsyncJobs;

CLoading_Character::~CLoading_Character()
{
	if (!m_Worker.joinable())
	{
		return;
	}

	Cancel_AsyncPreparation();

	const DWORD waited = WaitForSingleObject(m_Worker.native_handle(), 5000u);

	// 판단 1. 비동기 작업에 취소를 알린 뒤 워커가 실제로 끝나야 소멸할 수 있다. 제한 시간이나 대기 오류가 발생하면 워커가 접근할 객체만 먼저 해제하지 않는다.
	if (waited != WAIT_OBJECT_0)
	{
		OutputDebugStringA("[Loading][Character] Preparation shutdown exceeded its bound; exiting.\n");
		TerminateProcess(GetCurrentProcess(), waited == WAIT_TIMEOUT ? ERROR_TIMEOUT : ERROR_GEN_FAILURE);
		std::terminate();
	}

	m_AsyncPreparation->WorkerHandle.store(nullptr);
	m_Worker.join();
}

// Loader와 직업 변경 요청이 워커를 시작하기 전에 스킬 목록과 이펙트 ID를 복사한다.
shared_ptr<const Client::CLoading_Character::AUTHORING_INPUT> CLoading_Character::Capture_AuthoringInput(
	const CHARACTER_CLASS_ID characterClass)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.Authoring.Capture");
	auto result = std::make_shared<AUTHORING_INPUT>();
	result->Skills = CPlayerSkillCatalog::Get_Skills();

	if (result->Skills.empty())
	{
		OutputDebugStringA(
			"[Loading][Character] Player skills must be initialized before authoring snapshot capture.\n");
		return {};
	}

	const auto ids = CEffectCatalog::Get_EffectAssetIds();
	result->EffectAssetIds.insert(ids.begin(), ids.end());

	if (const auto* spec = CCharacterCatalog::Find_Spec(characterClass); spec && spec->pFaceSliderRace)
	{
		result->FaceSliderRace = spec->pFaceSliderRace;
	}

	return result;
}

// 새 레벨 세대를 시작하면 지난 방문의 준비 기록을 지우고 이전 비동기 결과의 등록을 막는다.
void CLoading_Character::Begin_LevelLoad(const uint32_t iLevelIndex)
{
	scoped_lock lock{s_CharacterAssetMutex};
	s_ReadyClassesByLevel.erase(iLevelIndex);
	++s_ClassLevelGenerations[iLevelIndex];
}

HRESULT CLoading_Character::Ensure_Prototypes(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint32_t iLevelIndex,
	const CHARACTER_CLASS_ID characterClass,
	const atomic_bool* cancellation,
	IModelProgress* progress,
	const shared_ptr<const AUTHORING_INPUT>& authoringInput,
	CLoading::CBatch* preparationBatch)
{
	uint64_t generation;
	{
		scoped_lock lock{s_CharacterAssetMutex};

		// 판단 1. Loader와 미리보기 화면이 호출한다. 이미 준비된 직업은 S_FALSE, 처음 등록한 직업은 S_OK를 반환한다.
		if (s_ReadyClassesByLevel[iLevelIndex].contains(static_cast<uint8_t>(characterClass)))
		{
			return S_FALSE;
		}

		generation = s_ClassLevelGenerations[iLevelIndex];
	}
	PREPARED_MODELS staged;
	shared_ptr<const PREPARED_PRESENTATION> presentation;
	const auto authoring = authoringInput ? authoringInput : Capture_AuthoringInput(characterClass);

	if (!authoring)
	{
		return E_FAIL;
	}

	CLoading::CBatch localBatch;
	const HRESULT result = Prepare_Models(
		pDevice,
		pContext,
		iLevelIndex,
		characterClass,
		cancellation,
		progress,
		staged,
		*authoring,
		presentation,
		preparationBatch ? *preparationBatch : localBatch);

	if (FAILED(result))
	{
		return result;
	}

	if (cancellation && cancellation->load(memory_order_acquire))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	return Commit_Models(iLevelIndex, characterClass, generation, staged, presentation);
}

bool_t CLoading_Character::Is_Ready(const uint32_t iLevelIndex, const CHARACTER_CLASS_ID characterClass)
{
	scoped_lock lock{s_CharacterAssetMutex};
	const auto level = s_ReadyClassesByLevel.find(iLevelIndex);

	return level != s_ReadyClassesByLevel.end() && level->second.contains(static_cast<uint8_t>(characterClass));
}

// 캐릭터는 원형 등록이 끝난 표현 자료를 공유 참조로 읽는다.
shared_ptr<const Client::CLoading_Character::PREPARED_PRESENTATION> CLoading_Character::Get_PreparedPresentation(
	const uint32_t level, const CHARACTER_CLASS_ID characterClass)
{
	scoped_lock lock{s_CharacterAssetMutex};
	const auto foundLevel = s_ReadyClassesByLevel.find(level);

	// 판단 1. s_ReadyClassesByLevel의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 {}를 반환한다.
	if (foundLevel == s_ReadyClassesByLevel.end())
	{
		return {};
	}

	const auto foundClass = foundLevel->second.find(static_cast<uint8_t>(characterClass));

	return foundClass == foundLevel->second.end() ? nullptr : foundClass->second;
}

// 기존 자료를 읽는 캐릭터가 있을 수 있어 수정한 스킬 바인딩은 새 사본으로 교체한다.
void CLoading_Character::Update_PreparedSkillBindings(
	const uint32_t level, const CHARACTER_CLASS_ID characterClass, const ANIMATION_SKILL_BINDING_DOCUMENT& document)
{
	scoped_lock lock{s_CharacterAssetMutex};

	const auto foundLevel = s_ReadyClassesByLevel.find(level);

	if (foundLevel == s_ReadyClassesByLevel.end())
	{
		return;
	}

	const auto foundClass = foundLevel->second.find(static_cast<uint8_t>(characterClass));

	if (foundClass == foundLevel->second.end())
	{
		return;
	}

	auto updated = std::make_shared<PREPARED_PRESENTATION>(*foundClass->second);

	updated->SkillBindings = document;
	updated->HasSkillBindings = true;
	updated->SkillStatus.clear();

	foundClass->second = std::move(updated);
}

// 선택창과 복제 담당자는 요청한 직업을 워커에서 준비하고 메인 프레임에서 등록 여부를 결정한다.
HRESULT CLoading_Character::Begin_AsyncPreparation(
	ComPtr<ID3D11Device> device,
	ComPtr<ID3D11DeviceContext> context,
	const uint32_t level,
	const CHARACTER_CLASS_ID characterClass)
{
	if (m_Worker.joinable())
	{
		return HRESULT_FROM_WIN32(ERROR_BUSY);
	}

	if (!device || !context || level >= ETOUI(LEVEL::END) ||
		!LostArk::Shared::Is_Supported_Playable_Character_Class(characterClass))
	{
		return E_INVALIDARG;
	}

	// 판단 1. 로더가 준비한 카탈로그에서 지원하는 직업만 워커에 넘긴다.
	if (!CActorCatalog::Find_Character(characterClass))
	{
		return E_FAIL;
	}

	if (Is_Ready(level, characterClass))
	{
		return S_FALSE;
	}

	auto job = std::make_shared<ASYNC_PREPARATION>();
	job->Level = level;
	job->CharacterClass = characterClass;
	job->Authoring = Capture_AuthoringInput(characterClass);

	if (!job->Authoring)
	{
		return E_FAIL;
	}

	{
		scoped_lock lock{s_CharacterAssetMutex};
		job->Generation = s_ClassLevelGenerations[level];
	}

	try
	{
		// 소유자와 취소 목록에 먼저 등록해야 워커가 시작한 직후에도 취소할 수 있다.
		{
			scoped_lock lock{s_AsyncJobsMutex};

			erase_if(s_AsyncJobs, ASYNC_PREPARATION::Is_Expired);
			s_AsyncJobs.push_back(job);
		}
		m_AsyncPreparation = job;
		m_Worker = thread(&ASYNC_PREPARATION::Run, job, device, context);
	}
	catch (...)
	{
		m_AsyncPreparation.reset();
		return E_FAIL;
	}

	job->WorkerHandle.store(m_Worker.native_handle());

	return S_OK;
}

// 워커는 준비 결과를 게시한 뒤 메인 스레드가 등록 여부를 결정할 때까지 기다린다.
void CLoading_Character::ASYNC_PREPARATION::Run(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

	try
	{
		{
			// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.Prepare.Worker");
			Result = FAILED(apartment) ? apartment
									   : Prepare_Models(
											 device,
											 context,
											 Level,
											 CharacterClass,
											 &Cancelled,
											 this,
											 Models,
											 *Authoring,
											 Presentation,
											 Batch);

			if (Cancelled.load())
			{
				Result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}
		}

		// 판단 1. 모델 준비에 성공한 워커가 직접 등록하지 않는다. 메인 스레드가 최신 선택을 보고 등록 여부를 확정할 때까지 모델과 표현 자료를 보유한다.
		if (SUCCEEDED(Result))
		{
			unique_lock lock{Mutex};
			ReadyForCommit = true;

			while (!CommitDecided && !Cancelled.load())
			{
				Decision.wait(lock);
			}

			if (!CommitDecided)
			{
				Result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}
		}
	}
	catch (const exception& error)
	{
		Result = E_FAIL;
		scoped_lock lock{Mutex};
		Status = error.what();
	}
	catch (...)
	{
		Result = E_FAIL;
	}

	// 등록하지 않은 모델은 워커가 해제해 메인 스레드의 Poll에 정리 비용을 넘기지 않는다.
	{
		// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.Retire.Worker");
		Models.clear();
		Presentation.reset();
		Authoring.reset();
	}

	if (SUCCEEDED(apartment))
	{
		CoUninitialize();
	}

	Completed.store(true, std::memory_order_release);
}

// 준비가 끝나면 호출자가 넘긴 선택 상태를 확인해 등록하거나 폐기한 뒤 워커를 회수한다.
bool_t CLoading_Character::Poll_AsyncPreparation(const bool_t commitWanted, HRESULT& outResult, string& outStatus)
{
	// 판단 1. 회수할 작업자가 없으면 이번 조회는 끝난 것으로 처리하되, 새로 등록한 모델이 없다는 S_FALSE를 함께 돌려준다.
	if (!m_Worker.joinable())
	{
		outResult = S_FALSE;
		return true;
	}

	const auto& job = m_AsyncPreparation;
	{
		scoped_lock lock{job->Mutex};
		outStatus = job->Status;

		// 판단 2. 워커가 모델을 모두 준비했고 결정이 남아 있을 때만 현재 선택을 확인한다. 같은 잠금 아래에서 등록 또는 취소 결과를 정한 뒤 대기 중인 워커를 깨운다.
		if (job->ReadyForCommit && !job->CommitDecided && !job->Cancelled.load())
		{
			job->Result =
				commitWanted
					? Commit_Models(job->Level, job->CharacterClass, job->Generation, job->Models, job->Presentation)
					: HRESULT_FROM_WIN32(ERROR_CANCELLED);
			job->CommitDecided = true;
			job->Decision.notify_all();
		}
	}
	const DWORD waited = WaitForSingleObject(m_Worker.native_handle(), 0u);

	// 판단 3. 등록 여부를 정한 뒤에도 워커가 모델 참조를 해제하는 중일 수 있다. 제한 시간 0의 조회로 이번 프레임에 복귀하고, 종료가 관측된 뒤에만 join한다.
	if (waited == WAIT_TIMEOUT)
	{
		return false;
	}

	// 판단 3-1. 핸들 조회 자체가 실패하면 워커가 끝났는지 확인할 수 없다. 작업 자료를 해제한 채 게임을 계속하는 대신 이 실행을 종료한다.
	if (waited != WAIT_OBJECT_0)
	{
		OutputDebugStringA("[Loading][Character] Could not observe preparation completion.\n");
		TerminateProcess(GetCurrentProcess(), ERROR_GEN_FAILURE);
		std::terminate();
	}

	job->WorkerHandle.store(nullptr);
	m_Worker.join();
	outResult = job->Result;

	if (FAILED(outResult) && outResult != HRESULT_FROM_WIN32(ERROR_CANCELLED))
	{
		outStatus = "Class model preparation failed (HRESULT " + std::to_string(static_cast<unsigned long>(outResult)) +
					"): " + job->Status;
	}

	m_AsyncPreparation.reset();

	return true;
}

void CLoading_Character::Cancel_AsyncPreparation()
{
	// 판단 1. m_AsyncPreparation의 멤버 Cancelled에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_AsyncPreparation)
	{
		return;
	}

	m_AsyncPreparation->Cancelled.store(true);
	m_AsyncPreparation->Decision.notify_all();
	m_AsyncPreparation->Batch.Cancel_SynchronousIo();

	if (m_Worker.joinable())
	{
		CancelSynchronousIo(m_Worker.native_handle());
	}
}

// 레벨 교체 전에 메인 스레드가 진행 중인 작업의 대기와 동기 I/O를 깨운다.
void CLoading_Character::Cancel_AllAsyncPreparations()
{
	scoped_lock lock{s_AsyncJobsMutex};

	for (const auto& weak : s_AsyncJobs)
	{
		const auto job = weak.lock();

		if (job && !job->Completed.load(std::memory_order_acquire))
		{
			const ULONGLONG now = GetTickCount64();

			ULONGLONG unset = 0u;

			job->TransitionCancelTick.compare_exchange_strong(unset, now);

			// 판단 1. 첫 전환 취소 시각을 보존해 다음 호출에서도 같은 60초 한도를 적용한다. 기한 안에는 워커의 대기와 동기 I/O를 깨우고, 넘기면 살아 있는 워커를 남긴 채 계속하지 않도록 프로세스를 종료한다.
			if (now - job->TransitionCancelTick.load() > 60000u)
			{
				OutputDebugStringA("[Loading][Character] Nonblocking transition drain exceeded 60 seconds; exiting.\n");
				TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT);
				std::terminate();
			}

			job->Cancelled.store(true);
			job->Decision.notify_all();
			job->Batch.Cancel_SynchronousIo();

			if (const HANDLE worker = job->WorkerHandle.load())
			{
				CancelSynchronousIo(worker);
			}
		}
	}
}

bool_t CLoading_Character::Has_ActivePreparations()
{
	scoped_lock lock{s_AsyncJobsMutex};

	// 판단 1. s_AsyncJobs의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& weak : s_AsyncJobs)
	{
		const auto job = weak.lock();

		if (job && !job->Completed.load(std::memory_order_acquire))
		{
			return true;
		}
	}

	return false;
}

NS_END
