// 준비 콜백의 실행 허가와 재사용 작업자 배정을 관리한다.
#include "Loading.h"
#include "Client_StdDefines.h"
#include <new>
#include <objbase.h>

NS_BEGIN(Client)

// 공용 작업자가 모두 바쁘더라도 새 배치는 호출자 스레드에서 직접 진행할 수 있다.
static constexpr size_t MAX_PREPARATION_WORKERS = 3u;

// 레벨과 이펙트의 동시 준비가 메인 스레드의 실행 몫까지 차지하지 않도록 제한한다.
static size_t Get_PreparationLimit() noexcept
{
	static const DWORD processors = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
	const size_t available = processors > 2u ? processors - 2u : 1u;

	return (min)(MAX_PREPARATION_WORKERS + 1u, available);
}

// 여러 호출자와 공용 작업자가 함께 쓰는 콜백 실행 한도다.
// 대기열에는 각 허가의 주소만 두고, 대기를 끝내기 전에 반드시 제거한다.
struct PREPARATION_BUDGET final
{
	mutex gate;
	condition_variable changed;
	deque<const void*> waiting;
	size_t active = 0u;
	bool exclusive = false;
};

static PREPARATION_BUDGET g_PreparationBudget;
static thread_local uint32_t g_PreparationDepth = 0u;
static thread_local bool g_PreparationExclusive = false;

// 각 콜백의 범위에만 허가를 부여한다. 배치가 작업자의 완료를 기다릴 때는 허가를 점유하지 않는다.
class CPreparationPermit final
{
public:
	CPreparationPermit& operator=(const CPreparationPermit&) = delete;

	explicit operator bool() const noexcept
	{
		return m_bEntered;
	}

private:
	static bool Is_Stopped(const atomic_bool* cancellation, const atomic<HRESULT>& result) noexcept
	{
		return FAILED(result.load(memory_order_acquire)) || (cancellation && cancellation->load(memory_order_acquire));
	}

	// 대기 중의 취소와 예외 모두 같은 잠금 안에서 다음 요청에 순서를 넘긴다.
	void Withdraw(PREPARATION_BUDGET& budget) const
	{
		budget.waiting.erase(find(budget.waiting.begin(), budget.waiting.end(), this));
		budget.changed.notify_all();
	}

	bool m_bEntered = false;

public:
	CPreparationPermit(const bool exclusive, const atomic_bool* cancellation, const atomic<HRESULT>& result)
	{
		if (Is_Stopped(cancellation, result))
		{
			return;
		}

		// 중첩 호출은 현재 콜백이 가진 허가를 빌려 자신이 끝나기를 기다리는 상황을 피한다.
		if (g_PreparationDepth != 0u)
		{
			++g_PreparationDepth;
			m_bEntered = true;
			return;
		}

		auto& budget = g_PreparationBudget;
		unique_lock lock(budget.gate);
		budget.waiting.push_back(this);

		try
		{
			while (!Is_Stopped(cancellation, result))
			{
				// 판단 1. 먼저 대기한 독점 요청을 일반 요청이 앞지르지 않는다.
				if (budget.waiting.front() == this && !budget.exclusive &&
					(exclusive ? budget.active == 0u : budget.active < Get_PreparationLimit()))
				{
					budget.waiting.pop_front();
					++budget.active;
					budget.exclusive = exclusive;
					g_PreparationDepth = 1u;
					g_PreparationExclusive = exclusive;
					m_bEntered = true;
					budget.changed.notify_all();
					return;
				}

				// 판단 2. 외부 플래그는 조건 변수를 깨우지 않으므로 해당 호출만 시간 제한을 두고 확인한다.
				if (cancellation)
				{
					budget.changed.wait_for(lock, chrono::milliseconds(10));
				}
				else
				{
					budget.changed.wait(lock);
				}
			}
		}
		catch (...)
		{
			Withdraw(budget);
			throw;
		}

		Withdraw(budget);
	}
	~CPreparationPermit()
	{
		if (!m_bEntered || --g_PreparationDepth != 0u)
		{
			return;
		}

		g_PreparationExclusive = false;
		auto& budget = g_PreparationBudget;
		scoped_lock lock(budget.gate);
		--budget.active;
		budget.exclusive = false;
		budget.changed.notify_all();
	}
	CPreparationPermit(const CPreparationPermit&) = delete;
};

// Run이 보유하는 참조 묶음이다. 마지막 작업자가 슬롯을 반환한 뒤에만 이 상태를 파괴한다.
struct CLoading::RUN_STATE final
{
	bool Cancelled() const noexcept
	{
		return cancellation && cancellation->load(memory_order_acquire);
	}

	// 가장 먼저 실패한 작업만 기록한다. 호출자는 작업자들이 모두 반환된 뒤 결과와 번호를 함께 읽는다.
	void Fail(const HRESULT failure, const size_t index) noexcept
	{
		HRESULT expected = S_OK;

		if (result.compare_exchange_strong(expected, failure, memory_order_acq_rel))
		{
			failedTask.store(index, memory_order_release);

			// COM 초기화처럼 허가를 얻기 전의 실패도 대기 중인 동료에게 알려야 한다.
			scoped_lock lock(g_PreparationBudget.gate);
			g_PreparationBudget.changed.notify_all();
		}
	}

	void Run() noexcept
	{
		size_t index = (numeric_limits<size_t>::max)();

		try
		{
			// 판단 1. 호출자와 공용 작업자가 같은 번호표를 사용한다. 이미 만든 출력의 폐기·등록은 호출자가 결정한다.
			while (SUCCEEDED(result.load(memory_order_acquire)) && !Cancelled())
			{
				// 번호만 원자적으로 나눈다. 슬롯에 쓴 결과는 모든 작업자가 반환된 뒤 호출자가 읽는다.
				index = next.fetch_add(1u, memory_order_relaxed);

				if (index >= taskCount)
				{
					return;
				}

				CPreparationPermit permit(exclusive, cancellation, result);

				if (!permit)
				{
					return;
				}

				const HRESULT prepared = preparation.Prepare(index);

				if (FAILED(prepared))
				{
					Fail(prepared, index);
					return;
				}
			}
		}
		catch (const bad_alloc&)
		{
			Fail(E_OUTOFMEMORY, index);
		}
		catch (...)
		{
			Fail(E_FAIL, index);
		}
	}

	// 호출자의 COM 상태는 건드리지 않는다. 공용 작업자에서만 이번 배치의 메시지 처리와 MTA 범위를 연다.
	void Run_Worker() noexcept
	{
		CScopedEngineMessages workerMessages(deferMessages);
		const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

		if (FAILED(apartment))
		{
			Fail(apartment, (numeric_limits<size_t>::max)());
			return;
		}

		Run();
		CoUninitialize();
	}
	CBatch& owner;
	const size_t taskCount;
	const atomic_bool* cancellation;
	IPreparation& preparation;
	const bool exclusive;
	const bool deferMessages = CScopedEngineMessages::Is_Active();
	atomic_size_t next{0u};
	atomic<HRESULT> result{S_OK};
	atomic_size_t failedTask{(numeric_limits<size_t>::max)()};
};

// 작업자 한 명은 한 배치에만 배정한다. 빈 슬롯이 없으면 호출자가 직접 남은 작업을 진행한다.
// 장치나 콜백을 대기열에 쌓지 않으므로 풀에 남는 상태는 스레드와 동기화 객체뿐이다.
class CLoading::CWorkerPool final
{
public:
	~CWorkerPool()
	{
		{
			scoped_lock lock(m_Mutex);

			m_bStopping = true;

			for (WORKER& worker : m_Workers)
			{
				worker.ready.notify_one();
			}
		}

		// 판단 1. 작업자의 마지막 슬롯 반환에도 같은 잠금이 필요하므로 잠금을 놓은 뒤 종료를 기다린다.
		for (WORKER& worker : m_Workers)
		{
			if (worker.workerThread.joinable())
			{
				worker.workerThread.join();
			}
		}
	}

	uint32_t Assign(RUN_STATE& state, const size_t requested)
	{
		scoped_lock lock(m_Mutex);
		uint32_t assigned = 0u;

		// 판단 1. 호출자가 하나의 실행 몫을 쓰므로 모든 배치가 공유하는 슬롯은 한도보다 하나 적다.
		const size_t count = Get_PreparationLimit() - 1u;

		for (size_t i = 0u; i < count; ++i)
		{
			WORKER& worker = m_Workers[i];

			if (m_bStopping || assigned == requested || state.Cancelled())
			{
				break;
			}

			if (worker.pState)
			{
				continue;
			}

			if (!worker.workerThread.joinable())
			{
				try
				{
					worker.workerThread = thread(&CWorkerPool::Thread_Main, this, &worker);
				}
				catch (const system_error&)
				{
					// 판단 2. 생성에 실패해도 호출자와 이미 배정된 작업자만으로 이번 배치를 끝낼 수 있다.
					break;
				}
			}

			worker.pState = &state;
			++assigned;
			worker.ready.notify_one();
		}

		return assigned;
	}

	// 슬롯이 다른 배치에 재배정되더라도 이전 배치의 완료 확인에는 영향을 주지 않는다.
	void Wait(const RUN_STATE& state) noexcept
	{
		unique_lock lock(m_Mutex);

		while (Has_Worker(state))
		{
			m_Released.wait(lock);
		}
	}

	void Cancel_SynchronousIo(const CBatch& owner) noexcept
	{
		// 핸들을 복사해 잠금 밖에서 사용하면 다음 배치의 I/O를 취소할 수 있다.
		scoped_lock lock(m_Mutex);

		for (WORKER& worker : m_Workers)
		{
			if (worker.pState && &worker.pState->owner == &owner)
			{
				CancelSynchronousIo(worker.workerThread.native_handle());
			}
		}
	}

private:
	// pState는 배정부터 메시지와 COM 정리가 끝날 때까지만 유효하다. 읽기와 교체는 m_Mutex로 보호한다.
	struct WORKER final
	{
		thread workerThread;
		condition_variable ready;
		RUN_STATE* pState = nullptr;
	};

	bool Has_Worker(const RUN_STATE& state) const noexcept
	{
		// 판단 1. m_Workers의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
		for (const WORKER& worker : m_Workers)
		{
			if (worker.pState == &state)
			{
				return true;
			}
		}

		return false;
	}

	void Thread_Main(WORKER* worker) noexcept
	{
		for (;;)
		{
			RUN_STATE* state = nullptr;
			{
				unique_lock lock(m_Mutex);

				while (!worker->pState && !m_bStopping)
				{
					worker->ready.wait(lock);
				}

				if (!worker->pState)
				{
					return;
				}

				state = worker->pState;
			}

			// 판단 1. 허가 대기와 실제 I/O 중에도 다른 배치의 배정과 취소가 진행되어야 한다.
			state->Run_Worker();
			{
				scoped_lock lock(m_Mutex);
				worker->pState = nullptr;
				m_Released.notify_all();
			}
		}
	}

	mutex m_Mutex;
	condition_variable m_Released;
	array<WORKER, MAX_PREPARATION_WORKERS> m_Workers;
	bool m_bStopping = false;
};

CLoading::CWorkerPool CLoading::s_WorkerPool;

// Loader와 각 준비 서비스는 이 호출이 끝난 뒤에만 출력 슬롯을 등록하거나 폐기한다.
CLoading::CBatch::RESULT CLoading::CBatch::Run(
	ID3D11Device* device, const size_t taskCount, const atomic_bool* cancellation, IPreparation& preparation)
{
	RESULT output;

	// 판단 1. device의 멤버 GetCreationFlags에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!device)
	{
		output.result = E_INVALIDARG;
		return output;
	}

	if (m_bRunning.exchange(true, memory_order_acq_rel))
	{
		output.result = HRESULT_FROM_WIN32(ERROR_BUSY);
		return output;
	}

	// 조기 반환도 같은 객체의 다음 Run을 허용한다. 작업자 반환은 아래에서 먼저 확인한다.
	struct RUN_COMPLETION final
	{
		atomic_bool& running;
		~RUN_COMPLETION()
		{
			running.store(false, memory_order_release);
		}
	} completion{m_bRunning};

	const bool exclusive = (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) != 0u;

	if (exclusive && g_PreparationDepth != 0u && !g_PreparationExclusive)
	{
		output.result = E_INVALIDARG;
		return output;
	}

	RUN_STATE state{*this, taskCount, cancellation, preparation, exclusive};

	try
	{
		if (taskCount != 0u && !state.Cancelled())
		{
			output.workerCount = 1u;

			// 판단 2. 중첩과 독점 작업은 호출자만 실행한다. 그 외에는 호출자 몫 하나를 남겨 두고 배정한다.
			if (!exclusive && g_PreparationDepth == 0u && taskCount > 1u)
			{
				const size_t limit = (min)(Get_PreparationLimit(), taskCount);
				output.workerCount += s_WorkerPool.Assign(state, limit - 1u);
			}

			state.Run();
		}
	}
	catch (const bad_alloc&)
	{
		state.Fail(E_OUTOFMEMORY, (numeric_limits<size_t>::max)());
	}
	catch (...)
	{
		state.Fail(E_FAIL, (numeric_limits<size_t>::max)());
	}

	// 일부만 배정하고 예외가 발생한 경우에도 콜백 참조를 회수한 뒤에 결과를 읽는다.
	s_WorkerPool.Wait(state);
	output.result = state.result.load(memory_order_acquire);
	output.failedTask = state.failedTask.load(memory_order_acquire);

	// 판단 3. output.result) && state.Cancelled(의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 output.result에
	// HRESULT_FROM_WIN32(ERROR_CANCELLED) 값을 저장한다.
	if (SUCCEEDED(output.result) && state.Cancelled())
	{
		output.result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	return output;
}

void CLoading::CBatch::Cancel_SynchronousIo() noexcept
{
	s_WorkerPool.Cancel_SynchronousIo(*this);
}

NS_END
