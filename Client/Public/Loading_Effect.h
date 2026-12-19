#pragma once

#include "Loading.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)

class CEffectLoadPreparationJob;
struct EFFECT_LOAD_JOB_COMMAND;

// 입장 로더와 플레이 중 준비 작업자가 같은 순서로 V1 이펙트를 준비하고 메인 스레드의 반영을 기다린다.
class CLoading_Effect final : public CLoading
{
public:
	// 입장과 플레이 중 요청은 같은 작업자에서 준비한다. 호출자는 반환까지 취소 플래그와 배치를 소유한다.
	static HRESULT Run_ProductPreparationWorker(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const shared_ptr<CEffectLoadPreparationJob>& pJob,
		const atomic<bool>* pCancellation = nullptr,
		CLoading::CBatch* pPreparationBatch = nullptr);
	static constexpr size_t PRODUCT_PREPARATION_WINDOW_CAPACITY = 3u;

private:
	// 한 번에 준비하는 대상은 슬롯별로 분리한다. 메인 스레드에는 요청 순서대로 한 건씩 전달한다.
	struct PREPARATION_WINDOW;

	static bool_t Is_Cancelled(const CEffectLoadPreparationJob& Job, const atomic<bool>* pCancellation);
	static bool_t Is_Current(const CEffectLoadPreparationJob& Job, const EFFECT_LOAD_JOB_COMMAND& Command);
};

NS_END
