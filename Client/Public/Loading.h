#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include <d3d11.h>

NS_BEGIN(Client)

// 각 도메인의 로더가 같은 실행 한도를 사용한다. 공용 작업자는 배치가 끝난 뒤에도 다음 요청을 기다린다.
class CLoading
{
protected:
	CLoading() = default;
	~CLoading() = default;

protected:
	// 셰이더 원형은 레벨별로 등록한다. 화면에 그리는 시점은 레벨이 정한다.
	HRESULT Ready_StaticMeshShader(uint32_t iLevelIndex);
	HRESULT Ready_AnimatedMeshShader(uint32_t iLevelIndex);

	// 실패 원인은 한 곳에서 출력한다. 도구가 조회할 상태가 있으면 같은 내용을 보관한다.
	static HRESULT Fail_Loading(string_view domain, string_view reason);
	static HRESULT Fail_Loading(string_view domain, string& status, string_view reason);

public:
	// 복구 버튼의 같은 사각형으로 레벨이 클릭을 검사하고 메인 스레드가 글자를 그린다.
	struct RECOVERY_RECT
	{
		f32_t fX{}, fY{}, fWidth{}, fHeight{};
	};

	// CLevel_Loading::Render에서만 호출한다. 작업자 풀에서는 즉시 컨텍스트를 사용하지 않는다.
	static void Draw_LoadingLine(
		const wstring_t& family,
		const wchar_t* text,
		const float2_t& topCenter,
		f32_t emSize,
		const fvector_t& color,
		const float2_t& viewportScale);
	static void Draw_RecoveryText(
		const RECOVERY_RECT& rect, const char_t* text, f32_t targetHeight, const float2_t& viewportScale);

public:
	// 작업자는 번호만 가져간다. 그 번호가 맵 그룹인지 캐릭터 모델인지 이펙트인지는 각 배치가 안다.
	class IPreparation
	{
	public:
		virtual HRESULT Prepare(size_t index) = 0;

	protected:
		~IPreparation() = default;
	};

	// 입장 로더와 플레이 중 직업 교체 화면은 같은 완료량을 각자 필요한 문구로 표시한다.
	class IModelProgress
	{
	public:
		virtual void Update_Progress(size_t completed, size_t total, const string& assetId) = 0;

	protected:
		~IModelProgress() = default;
	};

	// 준비 단계마다 독립된 배치를 둔다. 입력과 출력은 Run이 반환하기 전까지만 차용한다.
	class CBatch final
	{
	public:
		// 첫 실패를 기록한다. 특정 작업에 속하지 않는 실패와 취소는 failedTask가 최댓값일 수 있다.
		// workerCount는 호출자와 배정받은 작업자 수다. 실제 동시 실행 수를 측정한 값은 아니다.
		struct RESULT final
		{
			HRESULT result = S_OK;
			size_t failedTask = (numeric_limits<size_t>::max)();
			uint32_t workerCount = 0u;
		};

		// 각 작업은 서로 다른 출력 슬롯을 사용한다. 공유 데이터의 동기화와 결과 등록은 호출자가 맡는다.
		// 호출자는 반환까지 이 객체와 장치, 준비 작업이 참조하는 값, 취소 표식을 유지한다.
		// 최상위 작업은 모든 배치를 합쳐 최대 4개다. 이 중 공용 작업자는 최대 3개이며 작은 CPU에서는 더 줄인다.
		// SINGLETHREADED 장치의 작업은 이 배치들 사이에서만 독점한다. 중첩 호출은 부모의 허가로 순차 실행하며
		// 일반 허가를 독점 허가로 승격하는 요청은 거부한다.
		RESULT Run(ID3D11Device* device, size_t taskCount, const atomic_bool* cancellation, IPreparation& preparation);

		// 현재 이 배치에 배정된 작업자의 동기 I/O만 취소한다.
		// 외부 취소 표식 설정과 Run 호출자 자신의 동기 I/O 취소는 호출자가 맡는다.
		void Cancel_SynchronousIo() noexcept;

	private:
		// 같은 배치에 대한 두 번째 Run만 ERROR_BUSY로 거절한다.
		atomic_bool m_bRunning{false};
	};

protected:
	// 로더와 맵이 준비 중인 장치 참조는 자식 작업이 끝난 뒤 해제한다.
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;

private:
	// 실행 상태는 Run마다 새로 만들고, 모든 로더가 하나의 작업자 풀을 공유한다.
	struct RUN_STATE;
	class CWorkerPool;
	static CWorkerPool s_WorkerPool;

protected:
	CLoading(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
		: m_pDevice(move(pDevice)), m_pContext(move(pContext))
	{
	}
};

NS_END
