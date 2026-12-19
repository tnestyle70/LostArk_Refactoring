#include "Loading_Effect.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectJob.h"
#include "Effect_Presentation.h"
#include "Effect_DocumentRenderer.h"
#include "EffectFailureDiagnostic.h"

NS_BEGIN(Client)

// 한 번의 Run에서 빌린 입력은 자식 작업이 모두 끝날 때까지 유효하다.
// 각 작업은 자기 슬롯에만 쓰고 결과 전송은 Run이 반환한 뒤 생산자가 맡는다.
struct CLoading_Effect::PREPARATION_WINDOW final : public CLoading::IPreparation
{
	PREPARATION_WINDOW(
		const ComPtr<ID3D11Device>& device,
		const ComPtr<ID3D11DeviceContext>& context,
		const CEffectLoadPreparationJob& job,
		const atomic_bool* cancellation,
		const EFFECT_LOAD_JOB_COMMAND& command,
		const EFFECT_PRODUCT_LOAD_STAGE_BATCH& batch,
		size_t first)
		: pDevice(device), pContext(context), Job(job), pCancellation(cancellation), Command(command), Batch(batch),
		  iFirst(first)
	{
	}

	// 준비 작업 하나의 읽기 전용 결과와 실패 원인을 같은 슬롯에 둔다. 후속 단계는 해당 슬롯의 결과와 오류를 서로 대응시켜 수거한다.
	struct TARGET final
	{
		shared_ptr<const EFFECT_PRODUCT_LOADING_TARGET_STAGE> Staged;
		string Error;
	};

	HRESULT Prepare(size_t iSlot) override;
	void Prepare_Target(size_t iSlot);
	bool_t Ready_RenderResources(EFFECT_PRODUCT_LOADING_TARGET_STAGE& Effect, string& Error) const;
	EFFECT_LOAD_JOB_RESULT Build_Result(size_t iSlot, EFFECT_LOAD_PROGRESS_SNAPSHOT& Progress);

	const ComPtr<ID3D11Device>& pDevice;
	const ComPtr<ID3D11DeviceContext>& pContext;
	const CEffectLoadPreparationJob& Job;
	const atomic<bool>* pCancellation;
	const EFFECT_LOAD_JOB_COMMAND& Command;
	const EFFECT_PRODUCT_LOAD_STAGE_BATCH& Batch;
	size_t iFirst;
	array<TARGET, PRODUCT_PREPARATION_WINDOW_CAPACITY> Targets{};
};

// 대기 중 슬롯이 닫힌 경우와 종료 명령을 받은 경우의 처리를 한 곳에서 맞춘다.
static EFFECT_LOAD_MAILBOX_WAIT_RESULT Wait_LoadingCommand(
	CEffectLoadPreparationJob& Job, EFFECT_LOAD_JOB_COMMAND& Command)
{
	// 판단 1. 작업 시작과 개별 반영 확인 모두 같은 명령 슬롯을 사용한다.
	const auto result = Job.Wait_Pop_Command(Command);

	if (result != EFFECT_LOAD_MAILBOX_WAIT_RESULT::COMMAND)
	{
		return result;
	}

	if (!Command.Is_Valid())
	{
		return EFFECT_LOAD_MAILBOX_WAIT_RESULT::END;
	}

	if (Command.eKind == EFFECT_LOAD_JOB_COMMAND_KIND::CANCEL)
	{
		return EFFECT_LOAD_MAILBOX_WAIT_RESULT::CANCELLED;
	}

	if (Command.eKind == EFFECT_LOAD_JOB_COMMAND_KIND::CLOSE)
	{
		return EFFECT_LOAD_MAILBOX_WAIT_RESULT::CLOSED;
	}

	return result;
}

// 결과는 요청된 순서로 공개하므로 슬롯을 배정하기 전에 대상과 순서를 함께 확인한다.
static bool_t Matches_EffectTargets(
	const EFFECT_PRODUCT_LOAD_STAGE_BATCH& Batch, const EFFECT_LOAD_JOB_COMMAND& Command)
{
	if (Batch.Targets.size() != Command.EffectAssetIds.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0u; i < Batch.Targets.size(); ++i)
	{
		if (Batch.Targets[i].strEffectAssetId != Command.EffectAssetIds[i])
		{
			return false;
		}
	}

	return true;
}

// CLoader와 플레이 중 준비 작업자가 호출한다. 새 명령이 오면 세대와 대상 순서를 검증한 뒤,
// 최대 세 건씩 준비하고 메인 스레드가 앞선 한 건을 반영할 때마다 다음 결과를 보낸다.
HRESULT CLoading_Effect::Run_ProductPreparationWorker(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const shared_ptr<CEffectLoadPreparationJob>& pJob,
	const atomic<bool>* pCancellation,
	CBatch* pPreparationBatch)
{
	// 판단 1. 레벨이 이펙트 준비 작업을 요청하지 않았으면 작업자도 기다릴 명령이 없다. 이 경우 로더는 곧바로 준비 성공을 받는다.
	if (nullptr == pJob)
	{
		return S_OK;
	}

	CBatch LocalBatch;
	CBatch& PreparationBatch = pPreparationBatch ? *pPreparationBatch : LocalBatch;

	optional<EFFECT_LOAD_JOB_COMMAND> PendingBatchCommand;

	for (;;)
	{
		EFFECT_LOAD_JOB_COMMAND Command;

		// 판단 2. 앞 대상의 반영 응답을 기다리던 중 새 세대가 도착했으면 그 명령을 이번 배치의 입력으로 쓴다. 같은 명령을 우편함에서 두 번 기다리지 않는다.
		if (PendingBatchCommand.has_value())
		{
			Command = move(*PendingBatchCommand);
			PendingBatchCommand.reset();
		}
		else
		{
			const auto waitResult = Wait_LoadingCommand(*pJob, Command);

			// 판단 2-1. 취소는 로더가 중단 원인을 알 수 있는 HRESULT로 돌려준다. 수신함이 정상적으로 닫혔다면 준비할 일이 끝났으므로 S_OK로 빠져나간다.
			if (waitResult == EFFECT_LOAD_MAILBOX_WAIT_RESULT::CANCELLED)
			{
				return HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}

			if (waitResult == EFFECT_LOAD_MAILBOX_WAIT_RESULT::CLOSED)
			{
				return S_OK;
			}

			if (waitResult != EFFECT_LOAD_MAILBOX_WAIT_RESULT::COMMAND)
			{
				return E_FAIL;
			}
		}

		if (EFFECT_LOAD_JOB_COMMAND_KIND::ACCEPT_DISCOVERY != Command.eKind &&
			EFFECT_LOAD_JOB_COMMAND_KIND::REBASE != Command.eKind)
		{
			return E_FAIL;
		}

		const auto Batch = static_pointer_cast<const EFFECT_PRODUCT_LOAD_STAGE_BATCH>(Command.pImmutablePayload);

		// 판단 3. 명령의 대상 ID와 읽기 전용 배치의 대상 순서를 대조한다. 서로 다르면 같은 슬롯 번호의 준비 결과를 다른 이펙트에 반영할 수 있다.
		if (!Batch || !Matches_EffectTargets(*Batch, Command))
		{
			return E_FAIL;
		}

		EFFECT_LOAD_PROGRESS_SNAPSHOT Progress;
		Progress.iJobEpoch = Command.iJobEpoch;
		Progress.iCatalogRevision = Command.iCatalogRevision;
		Progress.ePhase = EFFECT_LOAD_PROGRESS_PHASE::TARGET_STAGE;
		Progress.bDeterminate = true;
		Progress.iTotal = static_cast<uint32_t>(Batch->Targets.size());
		Progress.strStatus = "Staging Product Effect resources.";
		pJob->Publish_Progress(Progress);

		bool_t bEpochRebased = false;

		// 판단 4. 한 번에 준비할 수 있는 수만큼 대상을 나눈다. 창을 준비하는 동안에도 취소되거나 세대가 바뀔 수 있어 실행 전후에 같은 상태를 다시 확인한다.
		for (size_t iWindow = 0u; iWindow < Batch->Targets.size(); iWindow += PRODUCT_PREPARATION_WINDOW_CAPACITY)
		{
			if (Is_Cancelled(*pJob, pCancellation))
			{
				return HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}

			if (pJob->Is_Closed())
			{
				return S_OK;
			}

			if (!Is_Current(*pJob, Command))
			{
				bEpochRebased = true;
				break;
			}

			const size_t iWindowCount = (min)(PRODUCT_PREPARATION_WINDOW_CAPACITY, Batch->Targets.size() - iWindow);
			PREPARATION_WINDOW Window{pDevice, pContext, *pJob, pCancellation, Command, *Batch, iWindow};
			Progress.strCurrentId = Batch->Targets[iWindow].strEffectAssetId;
			Progress.strStatus = "Preparing Product Effect document and device resource window.";
			pJob->Publish_Progress(Progress);

			const CBatch::RESULT Prepared = PreparationBatch.Run(pDevice.Get(), iWindowCount, pCancellation, Window);

			if (Is_Cancelled(*pJob, pCancellation))
			{
				return HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}

			if (pJob->Is_Closed())
			{
				return S_OK;
			}

			if (!Is_Current(*pJob, Command))
			{
				bEpochRebased = true;
				break;
			}

			if (FAILED(Prepared.result))
			{
				return Prepared.result;
			}

			// 판단 5. 준비가 끝난 슬롯을 요청 순서대로 전송한다. 응답을 받기 전에는 다음 결과를 공개하지 않는다.
			for (size_t iSlot = 0u; iSlot < iWindowCount; ++iSlot)
			{
				const size_t i = iWindow + iSlot;
				const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request = Batch->Targets[i];

				if (Is_Cancelled(*pJob, pCancellation))
				{
					return HRESULT_FROM_WIN32(ERROR_CANCELLED);
				}

				if (pJob->Is_Closed())
				{
					return S_OK;
				}

				if (!Is_Current(*pJob, Command))
				{
					bEpochRebased = true;
					break;
				}

				Progress.strCurrentId = Request.strEffectAssetId;
				EFFECT_LOAD_JOB_RESULT Result = Window.Build_Result(iSlot, Progress);
				const EFFECT_LOAD_RESULT_PUSH_RESULT PushResult = pJob->Push_Result_Wait(move(Result));

				if (EFFECT_LOAD_RESULT_PUSH_RESULT::REBASED == PushResult)
				{
					bEpochRebased = true;
					break;
				}

				if (EFFECT_LOAD_RESULT_PUSH_RESULT::CANCELLED == PushResult)
				{
					return HRESULT_FROM_WIN32(ERROR_CANCELLED);
				}

				if (EFFECT_LOAD_RESULT_PUSH_RESULT::CLOSED == PushResult)
				{
					return S_OK;
				}

				if (EFFECT_LOAD_RESULT_PUSH_RESULT::PUSHED != PushResult)
				{
					return E_FAIL;
				}

				// 응답을 기다리던 중 새 세대의 명령이 오면 이전 결과를 버리고 그 명령부터 처리한다.
				Progress.strStatus = "Waiting for Product Effect target commit acknowledgment.";
				pJob->Publish_Progress(Progress);
				EFFECT_LOAD_JOB_COMMAND AckCommand;
				const EFFECT_LOAD_MAILBOX_WAIT_RESULT AckWaitResult = Wait_LoadingCommand(*pJob, AckCommand);

				if (EFFECT_LOAD_MAILBOX_WAIT_RESULT::CANCELLED == AckWaitResult)
				{
					return HRESULT_FROM_WIN32(ERROR_CANCELLED);
				}

				if (EFFECT_LOAD_MAILBOX_WAIT_RESULT::CLOSED == AckWaitResult)
				{
					return S_OK;
				}

				if (EFFECT_LOAD_MAILBOX_WAIT_RESULT::COMMAND != AckWaitResult)
				{
					OutputDebugStringA("[Loader][Effect] Target commit ACK wait returned an invalid command.\n");
					return E_FAIL;
				}

				// 판단 5-1. 이전 세대의 반영 응답 대신 새 세대가 왔다. 남은 슬롯은 보내지 않고 받은 명령을 다음 배치의 시작점으로 보관한다.
				if (EFFECT_LOAD_JOB_COMMAND_KIND::REBASE == AckCommand.eKind)
				{
					PendingBatchCommand = move(AckCommand);
					bEpochRebased = true;
					break;
				}

				// 판단 5-2. 세대·카탈로그 버전·대상 ID가 모두 일치하는 응답만 한 건의 완료로 센다. 이 확인이 끝나야 작업자가 슬롯의 자원 참조를 놓는다.
				if (EFFECT_LOAD_JOB_COMMAND_KIND::TARGET_COMMIT_ACK != AckCommand.eKind ||
					AckCommand.iJobEpoch != Command.iJobEpoch ||
					AckCommand.iCatalogRevision != Command.iCatalogRevision || 1u != AckCommand.EffectAssetIds.size() ||
					AckCommand.EffectAssetIds.front() != Request.strEffectAssetId)
				{
					OutputDebugStringA(
						"[Loader][Effect] Target commit ACK identity does not match the staged target.\n");
					return E_FAIL;
				}

				Progress.iCompleted = static_cast<uint32_t>(i + 1u);
				Window.Targets[iSlot].Staged.reset();
				Progress.strCurrentId.clear();
				Progress.strStatus = Progress.iCompleted == Progress.iTotal ? "Finalizing Product Effect staging epoch."
																			: "Product Effect target committed.";
				pJob->Publish_Progress(Progress);
			}

			if (bEpochRebased)
			{
				break;
			}
		}

		if (bEpochRebased)
		{
			continue;
		}

		EFFECT_LOAD_JOB_RESULT Complete;
		Complete.eKind = EFFECT_LOAD_JOB_RESULT_KIND::EPOCH_STAGE_COMPLETE;
		Complete.iJobEpoch = Command.iJobEpoch;
		Complete.iCatalogRevision = Command.iCatalogRevision;

		const EFFECT_LOAD_RESULT_PUSH_RESULT CompleteResult = pJob->Push_Result_Wait(move(Complete));

		if (EFFECT_LOAD_RESULT_PUSH_RESULT::REBASED == CompleteResult)
		{
			continue;
		}

		if (EFFECT_LOAD_RESULT_PUSH_RESULT::CANCELLED == CompleteResult)
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		if (EFFECT_LOAD_RESULT_PUSH_RESULT::CLOSED == CompleteResult)
		{
			return S_OK;
		}

		if (EFFECT_LOAD_RESULT_PUSH_RESULT::PUSHED != CompleteResult)
		{
			return E_FAIL;
		}

		Progress.ePhase = EFFECT_LOAD_PROGRESS_PHASE::EPOCH_STAGE_COMPLETE;
		Progress.iCompleted = Progress.iTotal;
		Progress.strCurrentId.clear();
		Progress.strStatus = "Product Effect resource staging complete.";
		pJob->Publish_Progress(Progress);
	}
}

// 세대가 바뀌면 생산자가 배치 종료 후 이전 결과를 모두 버린다.
// 개별 이펙트 실패는 해당 슬롯에 기록해 다른 이펙트의 준비를 계속한다.
HRESULT CLoading_Effect::PREPARATION_WINDOW::Prepare(const size_t iSlot)
{
	if (Is_Cancelled(Job, pCancellation))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	if (Job.Is_Closed() || !Is_Current(Job, Command))
	{
		return S_OK;
	}

	// 판단 1. 예외는 해당 이펙트 한 건에서 끝낸다. 취소와 작업 세대 변경은 배치가 처리한다.
	// Engine::CProfilerScope targetScope(CGameInstance::Get().Get_Profiler(), "Effect.Prepare.WorkerTarget");
	try
	{
		Prepare_Target(iSlot);
	}
	catch (const exception& Error)
	{
		Targets[iSlot].Error = Error.what();
	}
	catch (...)
	{
		Targets[iSlot].Error.clear();
	}

	return S_OK;
}

// 한 슬롯은 한 작업자만 채운다. 세 단계가 끝나기 전에는 메인에 넘길 결과가 없다.
void CLoading_Effect::PREPARATION_WINDOW::Prepare_Target(const size_t iSlot)
{
	const auto& Request = Batch.Targets[iFirst + iSlot];
	auto& Target = Targets[iSlot];
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC Timer{"V1.prepare.slow", Request.strEffectAssetId, {}};

	if (!pDevice || !pContext)
	{
		Target.Error = "Missing effect device or context.";
		return;
	}

	auto pEffect = make_shared<EFFECT_PRODUCT_LOADING_TARGET_STAGE>();

	if (!CEffectCatalog::Stage_ProductLoadTarget(Request, pEffect->pCatalogStage, Target.Error))
	{
		return;
	}

	// 판단 1. 카탈로그 문서 후보를 얻은 뒤 메타데이터와 렌더 자원을 각각 준비한다. 세 단계가 모두 성공한 경우에만 준비본 소유권을 작업 결과로 넘긴다.
	if (!CEffectPresentationService::Prepare_ProductMetadata(pDevice, Request, *pEffect, Target.Error))
	{
		return;
	}

	if (!Ready_RenderResources(*pEffect, Target.Error))
	{
		return;
	}

	Target.Staged = move(pEffect);
}

// 장치 리소스에 문서와 같은 세대의 재질을 연결한다. 즉시 컨텍스트 호출과 최종 등록은 메인에 남긴다.
bool_t CLoading_Effect::PREPARATION_WINDOW::Ready_RenderResources(
	EFFECT_PRODUCT_LOADING_TARGET_STAGE& Effect, string& Error) const
{
	const auto& Catalog = *Effect.pCatalogStage;
	const auto& Request = Catalog.Request;

	// Engine::CProfilerScope profile(CGameInstance::Get().Get_Profiler(), "Effect.Prepare.Renderer");
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC Timer{"V1.prepare.renderer", Request.strEffectAssetId, {}};

	Error.clear();

	return CEffectDocumentRenderer::Stage_VisualProgramTarget(
		pDevice,
		pContext,
		Request.iCatalogRevision,
		{Request.strEffectAssetId, Catalog.pDocument, Catalog.pVisualProjection, Request.pMaterialProgramRegistry},
		Effect.pRendererStage,
		Error);
}

// 직전 대상의 반영으로 바뀐 렌더러 상태에 맞춰 다음 후보를 조정한다.
// 이 단계의 실패는 카탈로그와 렌더러의 일관성에 영향을 주므로 개별 실패 집계에서 제외한다.
EFFECT_LOAD_JOB_RESULT CLoading_Effect::PREPARATION_WINDOW::Build_Result(
	const size_t iSlot, EFFECT_LOAD_PROGRESS_SNAPSHOT& Progress)
{
	TARGET& Target = Targets[iSlot];
	const string& EffectId = Batch.Targets[iFirst + iSlot].strEffectAssetId;
	const bool_t bRendererRebaseFailed =
		Target.Staged &&
		!CEffectDocumentRenderer::Rebase_VisualProgramTargetStage(Target.Staged->pRendererStage, Target.Error);

	EFFECT_LOAD_JOB_RESULT Result;
	Result.eKind = bRendererRebaseFailed ? EFFECT_LOAD_JOB_RESULT_KIND::STRUCTURAL_FAILURE
										 : EFFECT_LOAD_JOB_RESULT_KIND::TARGET_STAGED;
	Result.iJobEpoch = Command.iJobEpoch;
	Result.iCatalogRevision = Command.iCatalogRevision;
	Result.strEffectAssetId = EffectId;

	if (Target.Staged && !bRendererRebaseFailed)
	{
		// 판단 1. 메인 스레드가 교체한 이전 자원을 작업자에서 해제하도록 ACK까지 슬롯의 참조를 유지한다.
		Result.pImmutablePayload = Target.Staged;
	}
	else
	{
		EFFECT_LOAD_FAILURE_RECEIPT Failure;
		Failure.iJobEpoch = Command.iJobEpoch;
		Failure.iCatalogRevision = Command.iCatalogRevision;
		Failure.strEffectAssetId = EffectId;
		Failure.iRootCode = E_FAIL;
		Failure.strRootMessage = Target.Error.empty() ? "Effect preparation failed." : move(Target.Error);
		Result.Failure = move(Failure);

		if (!bRendererRebaseFailed)
		{
			++Progress.iIsolatedFailureCount;
		}
	}

	return Result;
}

bool_t CLoading_Effect::Is_Cancelled(const CEffectLoadPreparationJob& Job, const atomic<bool>* pCancellation)
{
	return (pCancellation && pCancellation->load(memory_order_acquire)) || Job.Is_Cancelled();
}

bool_t CLoading_Effect::Is_Current(const CEffectLoadPreparationJob& Job, const EFFECT_LOAD_JOB_COMMAND& Command)
{
	return Job.Get_CurrentEpoch() == Command.iJobEpoch && Job.Get_CurrentCatalogRevision() == Command.iCatalogRevision;
}

NS_END
