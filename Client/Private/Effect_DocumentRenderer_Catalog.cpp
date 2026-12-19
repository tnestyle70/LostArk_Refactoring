#include "Effect_DocumentRenderer_Internal.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "Loading_EffectCatalog.h"
#include "Model.h"
#include "ActorCatalog.h"
#include "BinaryAsset/ModelAssetData.h"
#include <d3d11sdklayers.h>
#include <bit>
#include <cctype>
#include <cstring>
#include "Shader.h"
#include "Engine_RenderTypes.h"
#include "VIBuffer_DynamicTrail.h"
#include "VIBuffer_ParticleRect.h"
#include "VIBuffer_Rect.h"

NS_BEGIN(Client)
// 현재 이펙트 카탈로그의 재질 프로그램 레지스트리와 리비전을 얻어 같은 세대의 렌더 타깃을 준비한다.
bool_t CEffectDocumentRenderer::Prepare_Catalog(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint64_t iCatalogRevision,
	const vector<pair<string, shared_ptr<const EFFECT_DOCUMENT_DESC>>>& Documents,
	string& strOutError)
{
	const shared_ptr<const CEffectMaterialProgramRegistry> Registry = CEffectCatalog::Acquire_MaterialProgramRegistry();

	if (nullptr == Registry || Registry->Get_CatalogRevision() != iCatalogRevision)
	{
		strOutError = "Effect catalog preparation has no matching immutable "
					  "material-program generation.";
		return false;
	}

	vector<EFFECT_RENDER_PREWARM_TARGET> Targets;
	Targets.reserve(Documents.size());

	for (const auto& [EffectId, Document] : Documents)
	{
		Targets.push_back({EffectId, Document, nullptr, Registry});
	}

	return Prepare_VisualProgramCatalog(
		std::move(pDevice),
		std::move(pContext),
		iCatalogRevision,
		Targets,
		strOutError);
}

// 호출 위치 · CEffectDocumentRenderer::Prepare_Catalog
// g_iPreparedCatalogGeneration 값이 iStagedFromGeneration와 다른 경우 false를 반환한다. Staged의 내용을 g_PreparedEffectDocuments로 이동해 보관한다. pDevice의 Get 결과를 g_pPreparedDevice에 기록한다.
bool_t CEffectDocumentRenderer::Prepare_VisualProgramCatalog(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint64_t iCatalogRevision,
	const vector<EFFECT_RENDER_PREWARM_TARGET>& Targets,
	string& strOutError)
{
	const shared_ptr<const CEffectMaterialProgramRegistry> Registry =
		Targets.empty() ? nullptr : Targets.front().pMaterialProgramRegistry;

	if (nullptr == pDevice || nullptr == pContext || 0u == iCatalogRevision || Targets.empty() || nullptr == Registry ||
		Registry->Get_CatalogRevision() != iCatalogRevision || Registry->Get_BindingCount() > UINT32_MAX ||
		nullptr == Acquire_RendererCore(pDevice, pContext))
	{
		strOutError = "Effect product prewarm arguments or renderer core are invalid.";
		return false;
	}

	map<PREPARED_KEY, shared_ptr<const PREPARED_DOCUMENT>> Existing;
	shared_ptr<PRODUCT_PREWARM_SESSION> ExistingSession;
	uint64_t iStagedFromGeneration = 0u;
	{
		const scoped_lock Lock(g_EffectRenderCacheMutex);
		iStagedFromGeneration = g_iPreparedCatalogGeneration;

		if (g_pPreparedDevice == pDevice.Get() && g_iPreparedCatalogRevision == iCatalogRevision)
		{
			Existing = g_PreparedEffectDocuments;

			if (nullptr != g_pProductPrewarmSession && g_pProductPrewarmSession->pDevice == pDevice.Get() &&
				g_pProductPrewarmSession->pContext == pContext.Get() &&
				g_pProductPrewarmSession->iCatalogRevision == iCatalogRevision &&
				g_pProductPrewarmSession->pMaterialProgramRegistry.get() == Registry.get())
			{
				ExistingSession = g_pProductPrewarmSession;
			}
		}
	}
	map<PREPARED_KEY, shared_ptr<const PREPARED_DOCUMENT>> Staged;
	unordered_map<const EFFECT_DOCUMENT_DESC*, shared_ptr<const PREPARED_DOCUMENT>> StagedByIdentity;
	PREWARM_ASSET_CACHE SharedAssets =
		nullptr == ExistingSession ? PREWARM_ASSET_CACHE{} : ExistingSession->SharedAssets;
	unordered_set<string> EffectIds;
	CEffectDocumentRenderer Loader(pDevice, pContext);

	for (const EFFECT_RENDER_PREWARM_TARGET& Target : Targets)
	{
		const string& EffectId = Target.strEffectAssetId;
		const shared_ptr<const EFFECT_DOCUMENT_DESC>& Document = Target.pDocument;
		const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Projection = Target.pVisualProgramProjection;

		// 판단 1. EffectIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (EffectId.empty() || nullptr == Document || Target.pMaterialProgramRegistry.get() != Registry.get() ||
			EffectId != Document->strEffectAssetId ||
			(nullptr != Projection && (!Projection->Is_Valid() || Projection->Get_EffectAssetId() != EffectId ||
									   Projection->Get_DocumentShared().get() != Document.get())) ||
			!EffectIds.insert(EffectId).second)
		{
			strOutError = "Effect product prewarm contains an invalid or duplicate target.";
			return false;
		}

		const PREPARED_KEY Key{
			iCatalogRevision,
			EffectId,
			Build_ResourceSignature(*Document),
			nullptr == Projection ? string{} : Projection->Get_AdmissionTokenSha256()};
		const auto Reusable = Existing.find(Key);

		// 판단 2. Existing의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Reusable != Existing.end() && nullptr != Reusable->second &&
			Reusable->second->pCatalogDocumentIdentity == Document.get() &&
			Reusable->second->pVisualProgramProjection.get() == Projection.get() &&
			Reusable->second->pMaterialProgramRegistry.get() == Registry.get() &&
			Reusable->second->pImmutableDocument.get() == Document.get())
		{
			Staged.emplace(Key, Reusable->second);

			// 판단 2-1. StagedByIdentity의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!StagedByIdentity.emplace(Document.get(), Reusable->second).second)
			{
				strOutError = "Effect product prewarm reused one document identity twice.";
				return false;
			}

			continue;
		}

		shared_ptr<const PREPARED_DOCUMENT> Prepared;

		// 판단 3. StagedByIdentity.emplace도 Document를 사용하므로 먼저 Build_PreparedDocument의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!Loader.Build_PreparedDocument(
				iCatalogRevision,
				EffectId,
				*Document,
				&SharedAssets,
				Prepared,
				strOutError,
				nullptr,
				Projection,
				Document,
				Registry))
		{
			return false;
		}

		if (!StagedByIdentity.emplace(Document.get(), Prepared).second)
		{
			strOutError = "Effect product prewarm produced one document identity twice.";
			return false;
		}

		Staged.emplace(Key, std::move(Prepared));
	}

	auto StagedSession = std::make_shared<PRODUCT_PREWARM_SESSION>();
	StagedSession->pDevice = pDevice.Get();
	StagedSession->pContext = pContext.Get();
	StagedSession->iCatalogRevision = iCatalogRevision;
	StagedSession->pMaterialProgramRegistry = Registry;
	StagedSession->SharedAssets = std::move(SharedAssets);
	{
		const scoped_lock Lock(g_EffectRenderCacheMutex);

		if (g_iPreparedCatalogGeneration != iStagedFromGeneration)
		{
			strOutError = "Effect product prewarm cache changed during batch staging.";
			return false;
		}

		g_PreparedEffectDocuments = std::move(Staged);
		g_PreparedEffectDocumentsByIdentity = std::move(StagedByIdentity);
		g_pProductPrewarmSession = std::move(StagedSession);
		g_pPreparedDevice = pDevice.Get();
		g_iPreparedCatalogRevision = iCatalogRevision;
		++g_iPreparedCatalogGeneration;
		++g_iPreparedCatalogReplacementGeneration;
		++g_EffectRenderPrewarmProbe.iCatalogCommitCount;
		g_EffectRenderPrewarmProbe.iCatalogRevision = iCatalogRevision;
		g_EffectRenderPrewarmProbe.iMaterialProgramRegistryGeneration = Registry->Get_GenerationId();
		g_EffectRenderPrewarmProbe.iMaterialProgramBindingCount = static_cast<uint32_t>(Registry->Get_BindingCount());
		g_EffectRenderPrewarmProbe.iPreparedDocumentCount = static_cast<uint32_t>(g_PreparedEffectDocuments.size());
		g_EffectRenderPrewarmProbe.iMaterialProgramResolvedElementCount = 0u;

		for (const auto& [Key, Prepared] : g_PreparedEffectDocuments)
		{
			(void)Key;

			// 판단 4. Prepared의 참조를 얻은 경우에만 멤버 iMaterialProgramResolvedElementCount에 접근한다.
			if (nullptr != Prepared)
			{
				g_EffectRenderPrewarmProbe.iMaterialProgramResolvedElementCount +=
					Prepared->iMaterialProgramResolvedElementCount;
			}
		}
	}
	strOutError = "Prepared " + std::to_string(Targets.size()) +
				  " admitted animation Effect targets for catalog revision " + std::to_string(iCatalogRevision) + ".";

	return true;
}

// 시각 프로그램의 대상 데이터를 먼저 임시 Stage에 준비한 뒤 성공한 경우에만 Commit_VisualProgramTargetStage로 반영한다.
bool_t CEffectDocumentRenderer::Prepare_VisualProgramTarget(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint64_t iCatalogRevision,
	const EFFECT_RENDER_PREWARM_TARGET& Target,
	string& strOutError)
{
	shared_ptr<PRODUCT_TARGET_STAGE> Stage;

	if (!Stage_VisualProgramTarget(
			std::move(pDevice),
			std::move(pContext),
			iCatalogRevision,
			Target,
			Stage,
			strOutError))
	{
		return false;
	}

	return Commit_VisualProgramTargetStage(Stage, strOutError);
}

// 호출 위치 · CEffectDocumentRenderer::Prepare_VisualProgramTarget
bool_t CEffectDocumentRenderer::Stage_VisualProgramTarget(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContextIdentity,
	const uint64_t iCatalogRevision,
	const EFFECT_RENDER_PREWARM_TARGET& Target,
	shared_ptr<PRODUCT_TARGET_STAGE>& OutStage,
	string& strOutError)
{
	OutStage.reset();

	const CTargetPreparationTimer PreparationTimer;
	const string& EffectId = Target.strEffectAssetId;
	const shared_ptr<const EFFECT_DOCUMENT_DESC>& Document = Target.pDocument;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Projection = Target.pVisualProgramProjection;
	const shared_ptr<const CEffectMaterialProgramRegistry>& Registry = Target.pMaterialProgramRegistry;

	// 판단 1-1. 증분 예열은 같은 장치·리비전의 레지스트리와 같은 이펙트 문서·투영에서 출발해야 한다.
	// 하나라도 다르면 이 요청에 준비 진행 상태를 만들지 않는다.
	if (nullptr == pDevice || nullptr == pContextIdentity || 0u == iCatalogRevision || EffectId.empty() ||
		nullptr == Document || nullptr == Registry || Registry->Get_CatalogRevision() != iCatalogRevision ||
		Registry->Get_BindingCount() > UINT32_MAX || EffectId != Document->strEffectAssetId ||
		(nullptr != Projection && (!Projection->Is_Valid() || Projection->Get_EffectAssetId() != EffectId ||
								   Projection->Get_DocumentShared().get() != Document.get())))
	{
		strOutError = "Effect incremental Product prewarm target is invalid.";
		return false;
	}

	string strCoreError;
	const shared_ptr<EFFECT_RENDERER_CORE> RendererCore =
		Acquire_RendererCore(pDevice, pContextIdentity, &strCoreError);

	if (nullptr == RendererCore)
	{
		// Loading의 Effect ID에 공통 자원 실패 원인을 덧붙여 콘텐츠 오류와 구별한다.
		strOutError = "Effect incremental Product prewarm renderer core is unavailable.";

		if (!strCoreError.empty())
		{
			strOutError += " " + strCoreError;
		}

		return false;
	}

	auto Stage = std::make_shared<PRODUCT_TARGET_STAGE>();
	Stage->pDevice = pDevice;
	Stage->pContextIdentity = pContextIdentity;
	Stage->iCatalogRevision = iCatalogRevision;
	Stage->strEffectAssetId = EffectId;
	Stage->pDocument = Document;
	Stage->pVisualProgramProjection = Projection;
	Stage->pMaterialProgramRegistry = Registry;
	Stage->pRendererCoreIdentity = RendererCore;
	Stage->Key = PREPARED_KEY{
		iCatalogRevision,
		EffectId,
		Build_ResourceSignature(*Document),
		nullptr == Projection ? string{} : Projection->Get_AdmissionTokenSha256()};
	PREWARM_ASSET_CACHE StagedSharedAssets;
	bool_t bMergeExisting = false;
	{
		const scoped_lock Lock(g_EffectRenderCacheMutex);
		const auto CurrentRendererCore = g_EffectRendererCores.find(pDevice.Get());

		// 판단 1. g_EffectRendererCores의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (CurrentRendererCore == g_EffectRendererCores.end() ||
			CurrentRendererCore->second.get() != RendererCore.get())
		{
			strOutError = "Effect renderer core identity changed before target staging.";
			return false;
		}

		Stage->iStagedFromGeneration = g_iPreparedCatalogGeneration;
		Stage->iStagedFromReplacementGeneration = g_iPreparedCatalogReplacementGeneration;
		Stage->pStagedFromDevice = g_pPreparedDevice;
		Stage->iStagedFromRevision = g_iPreparedCatalogRevision;
		bMergeExisting = g_pPreparedDevice == pDevice.Get() && g_iPreparedCatalogRevision == iCatalogRevision;

		if (bMergeExisting && nullptr != g_pProductPrewarmSession &&
			(g_pProductPrewarmSession->pDevice != pDevice.Get() ||
			 g_pProductPrewarmSession->pContext != pContextIdentity.Get() ||
			 g_pProductPrewarmSession->iCatalogRevision != iCatalogRevision ||
			 g_pProductPrewarmSession->pMaterialProgramRegistry.get() != Registry.get()))
		{
			strOutError = "Effect incremental Product prewarm session identity changed.";
			return false;
		}

		if (bMergeExisting)
		{
			const auto Existing = g_PreparedEffectDocuments.find(Stage->Key);

			// 판단 2. Existing가 g_PreparedEffectDocuments의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (Existing != g_PreparedEffectDocuments.end())
			{
				if (nullptr == Existing->second || Existing->second->pCatalogDocumentIdentity != Document.get() ||
					Existing->second->pVisualProgramProjection.get() != Projection.get() ||
					Existing->second->pMaterialProgramRegistry.get() != Registry.get() ||
					Existing->second->pImmutableDocument.get() != Document.get())
				{
					strOutError = "Effect incremental Product prewarm duplicate identity diverged.";
					return false;
				}

				Stage->pPrepared = Existing->second;
				Stage->bAlreadyPrepared = true;
				Stage->strCommitSuccessStatus = "Product Effect target is already prepared.";
				string StageStatus = "Product Effect target is already prepared.";
				OutStage = std::move(Stage);
				strOutError.swap(StageStatus);
				return true;
			}

			const auto SameId = std::find_if(
				g_PreparedEffectDocuments.begin(),
				g_PreparedEffectDocuments.end(),
				[&EffectId, iCatalogRevision](const auto& Entry)
				{
					return Entry.first.iCatalogRevision == iCatalogRevision && Entry.first.strEffectAssetId == EffectId;
				});

			if (SameId != g_PreparedEffectDocuments.end())
			{
				strOutError = "Effect incremental Product prewarm found a stale target identity.";
				return false;
			}

			// 판단 3. g_pProductPrewarmSession의 참조를 얻은 경우에만 멤버 SharedAssets에 접근한다.
			if (nullptr != g_pProductPrewarmSession)
			{
				StagedSharedAssets = g_pProductPrewarmSession->SharedAssets;
			}

			Stage->CandidateDocuments = g_PreparedEffectDocuments;
			Stage->CandidateDocumentsByIdentity = g_PreparedEffectDocumentsByIdentity;
		}
	}

	CEffectDocumentRenderer Loader(pDevice, pContextIdentity);
	shared_ptr<const PREPARED_DOCUMENT> Prepared;

	// 판단 4. Stage->CandidateDocumentsByIdentity.emplace도 Document를 사용하므로 먼저 Build_PreparedDocument의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Loader.Build_PreparedDocument(
			iCatalogRevision,
			EffectId,
			*Document,
			&StagedSharedAssets,
			Prepared,
			strOutError,
			nullptr,
			Projection,
			Document,
			Registry))
	{
		return false;
	}

	Stage->pPrepared = Prepared;
	Stage->pCandidateSession = std::make_shared<PRODUCT_PREWARM_SESSION>();
	Stage->pCandidateSession->pDevice = pDevice.Get();
	Stage->pCandidateSession->pContext = pContextIdentity.Get();
	Stage->pCandidateSession->iCatalogRevision = iCatalogRevision;
	Stage->pCandidateSession->pMaterialProgramRegistry = Registry;
	Stage->pCandidateSession->SharedAssets = std::move(StagedSharedAssets);

	// 판단 5. Stage->CandidateDocuments의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
	if (!Stage->CandidateDocuments.emplace(Stage->Key, Prepared).second ||
		!Stage->CandidateDocumentsByIdentity.emplace(Document.get(), Prepared).second)
	{
		strOutError = "Effect incremental Product prewarm merge identity is duplicate.";
		return false;
	}

	uint64_t iResolvedElementCount = 0u;

	for (const auto& [PreparedKey, PreparedEntry] : Stage->CandidateDocuments)
	{
		(void)PreparedKey;

		if (nullptr != PreparedEntry)
		{
			iResolvedElementCount += PreparedEntry->iMaterialProgramResolvedElementCount;
		}
	}

	if (iResolvedElementCount > UINT32_MAX || Stage->CandidateDocuments.size() > UINT32_MAX)
	{
		strOutError = "Effect incremental Product prewarm candidate exceeds probe bounds.";
		return false;
	}

	Stage->iResolvedElementCount = static_cast<uint32_t>(iResolvedElementCount);
	Stage->strCommitSuccessStatus = "Incrementally committed Product Effect target " + EffectId +
									" for catalog revision " + std::to_string(iCatalogRevision) + ".";
	string StageStatus = "Staged Product Effect target " + EffectId + " for owner-thread commit.";
	OutStage = std::move(Stage);
	strOutError.swap(StageStatus);

	return true;
}

// g_iPreparedCatalogGeneration 값이 Stage->iStagedFromGeneration와 같은 경우 true를 반환한다. g_EffectRendererCores에 find를 전달한다.
bool_t CEffectDocumentRenderer::Rebase_VisualProgramTargetStage(
	const shared_ptr<PRODUCT_TARGET_STAGE>& Stage, string& strOutError)
{
	// 판단 1. Stage의 멤버 pDevice에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Stage || Stage->bConsumed || !Stage->pPrepared || !Stage->pDocument || !Stage->pMaterialProgramRegistry)
	{
		strOutError = "Effect parallel target rebase has no valid prepared candidate.";
		return false;
	}

	try
	{
		map<PREPARED_KEY, shared_ptr<const PREPARED_DOCUMENT>> Documents;
		unordered_map<const EFFECT_DOCUMENT_DESC*, shared_ptr<const PREPARED_DOCUMENT>> ByIdentity;
		shared_ptr<PRODUCT_PREWARM_SESSION> Session;
		uint64_t generation = 0u;
		uint64_t replacementGeneration = 0u;
		ID3D11Device* device = nullptr;
		uint64_t revision = 0u;
		{
			const scoped_lock Lock(g_EffectRenderCacheMutex);
			const auto core = g_EffectRendererCores.find(Stage->pDevice.Get());

			// A window may be the first admission into a new catalog session.
			// Only its first additive target may advance the replacement marker;
			// arbitrary replace/clear and a return to an old session remain stale.
			const bool adoptsNewSession =
				(Stage->pStagedFromDevice != Stage->pDevice.Get() ||
				 Stage->iStagedFromRevision != Stage->iCatalogRevision) &&
				Stage->iStagedFromReplacementGeneration != UINT64_MAX &&
				g_iPreparedCatalogReplacementGeneration == Stage->iStagedFromReplacementGeneration + 1u &&
				g_iPreparedCatalogAdoptionGeneration == g_iPreparedCatalogReplacementGeneration;

			// 판단 2. g_EffectRendererCores의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if ((!adoptsNewSession &&
				 g_iPreparedCatalogReplacementGeneration != Stage->iStagedFromReplacementGeneration) ||
				core == g_EffectRendererCores.end() || core->second.get() != Stage->pRendererCoreIdentity.get())
			{
				strOutError = "Effect parallel target was invalidated by catalog replacement or clear.";
				return false;
			}

			if (g_iPreparedCatalogGeneration == Stage->iStagedFromGeneration)
			{
				return true;
			}

			// Only additive commits in this exact session are compatible. A new
			// device, registry or authoring replacement must never revive stale work.
			if (g_pPreparedDevice != Stage->pDevice.Get() || g_iPreparedCatalogRevision != Stage->iCatalogRevision ||
				!g_pProductPrewarmSession || g_pProductPrewarmSession->pContext != Stage->pContextIdentity.Get() ||
				g_pProductPrewarmSession->pMaterialProgramRegistry.get() != Stage->pMaterialProgramRegistry.get())
			{
				strOutError = "Effect parallel target prewarm session identity changed.";
				return false;
			}

			generation = g_iPreparedCatalogGeneration;
			replacementGeneration = g_iPreparedCatalogReplacementGeneration;
			device = g_pPreparedDevice;
			revision = g_iPreparedCatalogRevision;

			if (Stage->bAlreadyPrepared)
			{
				const auto existing = g_PreparedEffectDocuments.find(Stage->Key);

				if (existing == g_PreparedEffectDocuments.end() || existing->second.get() != Stage->pPrepared.get())
				{
					strOutError = "Effect parallel target prepared identity changed.";
					return false;
				}

				Stage->iStagedFromGeneration = generation;
				Stage->iStagedFromReplacementGeneration = replacementGeneration;
				Stage->pStagedFromDevice = device;
				Stage->iStagedFromRevision = revision;
				return true;
			}

			for (const auto& [key, prepared] : g_PreparedEffectDocuments)
			{
				(void)prepared;

				if (key.strEffectAssetId == Stage->strEffectAssetId)
				{
					strOutError = "Effect parallel target duplicates a committed target identity.";
					return false;
				}
			}

			Documents = g_PreparedEffectDocuments;
			ByIdentity = g_PreparedEffectDocumentsByIdentity;
			Session = std::make_shared<PRODUCT_PREWARM_SESSION>(*g_pProductPrewarmSession);
		}

		// 판단 3. Documents의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Stage->pCandidateSession || !Documents.emplace(Stage->Key, Stage->pPrepared).second ||
			!ByIdentity.emplace(Stage->pDocument.get(), Stage->pPrepared).second)
		{
			strOutError = "Effect parallel target merge identity is incomplete.";
			return false;
		}

		// Keep resources already committed by earlier targets and add this
		// candidate's resources. Prepared documents retain their exact own refs.
		const auto& added = Stage->pCandidateSession->SharedAssets;
		Session->SharedAssets.NonAnimatedModels.insert(added.NonAnimatedModels.begin(), added.NonAnimatedModels.end());
		Session->SharedAssets.AnimatedModelPrototypes.insert(
			added.AnimatedModelPrototypes.begin(),
			added.AnimatedModelPrototypes.end());
		Session->SharedAssets.Textures.insert(added.Textures.begin(), added.Textures.end());
		uint64_t resolvedCount = 0u;

		for (const auto& [key, prepared] : Documents)
		{
			(void)key;

			if (prepared)
			{
				resolvedCount += prepared->iMaterialProgramResolvedElementCount;
			}
		}

		if (resolvedCount > UINT32_MAX || Documents.size() > UINT32_MAX)
		{
			strOutError = "Effect parallel target merge exceeds probe bounds.";
			return false;
		}

		{
			const scoped_lock Lock(g_EffectRenderCacheMutex);

			if (g_iPreparedCatalogGeneration != generation ||
				g_iPreparedCatalogReplacementGeneration != replacementGeneration)
			{
				strOutError = "Effect parallel target cache changed while rebuilding its candidate.";
				return false;
			}

			Stage->CandidateDocuments.swap(Documents);
			Stage->CandidateDocumentsByIdentity.swap(ByIdentity);
			Stage->pCandidateSession.swap(Session);
			Stage->iResolvedElementCount = static_cast<uint32_t>(resolvedCount);
			Stage->iStagedFromGeneration = generation;
			Stage->iStagedFromReplacementGeneration = replacementGeneration;
			Stage->pStagedFromDevice = device;
			Stage->iStagedFromRevision = revision;
		}
		return true;
	}
	catch (...)
	{
		strOutError.clear();
		return false;
	}
}

// pStage->strCommitSuccessStatus가 비어 있는 경우 false를 반환한다.
bool_t CEffectDocumentRenderer::Commit_VisualProgramTargetStage(
	const shared_ptr<PRODUCT_TARGET_STAGE>& pStage, string& strOutError)
{
	const auto CommitStarted = std::chrono::steady_clock::now();

	// 판단 1. pStage의 멤버 bConsumed에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pStage || nullptr == pStage->pDevice || nullptr == pStage->pContextIdentity ||
		0u == pStage->iCatalogRevision || pStage->strEffectAssetId.empty() || nullptr == pStage->pDocument ||
		nullptr == pStage->pMaterialProgramRegistry || nullptr == pStage->pRendererCoreIdentity ||
		pStage->pMaterialProgramRegistry->Get_CatalogRevision() != pStage->iCatalogRevision ||
		pStage->strEffectAssetId != pStage->pDocument->strEffectAssetId)
	{
		strOutError = "Effect incremental Product prewarm staged target is invalid.";
		return false;
	}

	const scoped_lock Lock(g_EffectRenderCacheMutex);

	if (pStage->bConsumed)
	{
		strOutError = "Effect incremental Product prewarm staged target was already consumed.";
		return false;
	}

	if (pStage->strCommitSuccessStatus.empty())
	{
		strOutError = "Effect incremental Product prewarm staged target has no commit status.";
		return false;
	}

	if (g_iPreparedCatalogReplacementGeneration != pStage->iStagedFromReplacementGeneration ||
		g_iPreparedCatalogGeneration != pStage->iStagedFromGeneration ||
		g_pPreparedDevice != pStage->pStagedFromDevice || g_iPreparedCatalogRevision != pStage->iStagedFromRevision)
	{
		strOutError = "Effect incremental Product prewarm cache changed during staging.";
		return false;
	}

	const auto CurrentRendererCore = g_EffectRendererCores.find(pStage->pDevice.Get());

	// 판단 2. g_EffectRendererCores의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (CurrentRendererCore == g_EffectRendererCores.end() ||
		CurrentRendererCore->second.get() != pStage->pRendererCoreIdentity.get())
	{
		strOutError = "Effect renderer core identity changed before target commit.";
		return false;
	}

	if (pStage->bAlreadyPrepared)
	{
		const auto Existing = g_PreparedEffectDocuments.find(pStage->Key);

		if (Existing == g_PreparedEffectDocuments.end() || nullptr == Existing->second ||
			Existing->second.get() != pStage->pPrepared.get() ||
			Existing->second->pCatalogDocumentIdentity != pStage->pDocument.get() ||
			Existing->second->pVisualProgramProjection.get() != pStage->pVisualProgramProjection.get() ||
			Existing->second->pMaterialProgramRegistry.get() != pStage->pMaterialProgramRegistry.get())
		{
			strOutError = "Effect incremental Product prewarm prepared identity changed before commit.";
			return false;
		}

		pStage->bConsumed = true;
		++g_EffectRenderPrewarmProbe.iTargetCommitCount;
		g_EffectRenderPrewarmProbe.iTargetCommitMaximumMicroseconds =
			(std::max)(g_EffectRenderPrewarmProbe.iTargetCommitMaximumMicroseconds,
					   static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
												 std::chrono::steady_clock::now() - CommitStarted)
												 .count()));
		strOutError.swap(pStage->strCommitSuccessStatus);
		return true;
	}

	if (nullptr == pStage->pPrepared || nullptr == pStage->pCandidateSession ||
		pStage->pCandidateSession->pDevice != pStage->pDevice.Get() ||
		pStage->pCandidateSession->pContext != pStage->pContextIdentity.Get() ||
		pStage->pCandidateSession->iCatalogRevision != pStage->iCatalogRevision ||
		pStage->pCandidateSession->pMaterialProgramRegistry.get() != pStage->pMaterialProgramRegistry.get())
	{
		strOutError = "Effect incremental Product prewarm candidate session is invalid.";
		return false;
	}

	const auto Candidate = pStage->CandidateDocuments.find(pStage->Key);
	const auto CandidateByIdentity = pStage->CandidateDocumentsByIdentity.find(pStage->pDocument.get());

	if (Candidate == pStage->CandidateDocuments.end() ||
		CandidateByIdentity == pStage->CandidateDocumentsByIdentity.end() ||
		Candidate->second.get() != pStage->pPrepared.get() ||
		CandidateByIdentity->second.get() != pStage->pPrepared.get())
	{
		strOutError = "Effect incremental Product prewarm candidate identity is incomplete.";
		return false;
	}

	// The first session admits sibling candidates prepared from an empty cache.
	// Replacing an existing session is destructive, including A -> B -> A.
	if (g_pPreparedDevice &&
		(g_pPreparedDevice != pStage->pDevice.Get() || g_iPreparedCatalogRevision != pStage->iCatalogRevision ||
		 (g_pProductPrewarmSession &&
		  (g_pProductPrewarmSession->pContext != pStage->pContextIdentity.Get() ||
		   g_pProductPrewarmSession->pMaterialProgramRegistry.get() != pStage->pMaterialProgramRegistry.get()))))
	{
		++g_iPreparedCatalogReplacementGeneration;
		g_iPreparedCatalogAdoptionGeneration = g_iPreparedCatalogReplacementGeneration;
	}

	g_PreparedEffectDocuments.swap(pStage->CandidateDocuments);
	g_PreparedEffectDocumentsByIdentity.swap(pStage->CandidateDocumentsByIdentity);
	g_pProductPrewarmSession.swap(pStage->pCandidateSession);
	g_pPreparedDevice = pStage->pDevice.Get();
	g_iPreparedCatalogRevision = pStage->iCatalogRevision;
	++g_iPreparedCatalogGeneration;
	++g_EffectRenderPrewarmProbe.iCatalogCommitCount;
	g_EffectRenderPrewarmProbe.iCatalogRevision = pStage->iCatalogRevision;
	g_EffectRenderPrewarmProbe.iMaterialProgramRegistryGeneration =
		pStage->pMaterialProgramRegistry->Get_GenerationId();
	g_EffectRenderPrewarmProbe.iMaterialProgramBindingCount =
		static_cast<uint32_t>(pStage->pMaterialProgramRegistry->Get_BindingCount());
	g_EffectRenderPrewarmProbe.iPreparedDocumentCount = static_cast<uint32_t>(g_PreparedEffectDocuments.size());
	g_EffectRenderPrewarmProbe.iMaterialProgramResolvedElementCount = pStage->iResolvedElementCount;
	pStage->bConsumed = true;
	++g_EffectRenderPrewarmProbe.iTargetCommitCount;
	g_EffectRenderPrewarmProbe.iTargetCommitMaximumMicroseconds =
		(std::max)(g_EffectRenderPrewarmProbe.iTargetCommitMaximumMicroseconds,
				   static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
											 std::chrono::steady_clock::now() - CommitStarted)
											 .count()));
	strOutError.swap(pStage->strCommitSuccessStatus);

	return true;
}

// 호출 위치 · CEffectPresentationService::Replace_ProductPreparedTarget(Effect_Presentation.cpp)
// StagedDocuments의 내용을 g_PreparedEffectDocuments로 이동해 보관한다. Registry의 Get_GenerationId 결과를 g_EffectRenderPrewarmProbe.iMaterialProgramRegistryGeneration에 기록한다.
bool_t CEffectDocumentRenderer::Replace_VisualProgramTarget(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint64_t iCatalogRevision,
	const EFFECT_RENDER_PREWARM_TARGET& Target,
	string& strOutError)
{
	const string& EffectId = Target.strEffectAssetId;
	const shared_ptr<const EFFECT_DOCUMENT_DESC>& Document = Target.pDocument;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Projection = Target.pVisualProgramProjection;
	const shared_ptr<const CEffectMaterialProgramRegistry>& Registry = Target.pMaterialProgramRegistry;

	// 판단 1-1. 교체 대상의 장치와 레지스트리 리비전, 투영이 가진 문서 포인터를 대조한다.
	// 맞지 않거나 렌더러 코어를 얻지 못하면 기존 대상을 교체하지 않는다.
	if (nullptr == pDevice || nullptr == pContext || 0u == iCatalogRevision || EffectId.empty() ||
		nullptr == Document || nullptr == Registry || Registry->Get_CatalogRevision() != iCatalogRevision ||
		EffectId != Document->strEffectAssetId ||
		(nullptr != Projection && (!Projection->Is_Valid() || Projection->Get_EffectAssetId() != EffectId ||
								   Projection->Get_DocumentShared().get() != Document.get())) ||
		nullptr == Acquire_RendererCore(pDevice, pContext))
	{
		strOutError = "Effect Product replacement target is invalid.";
		return false;
	}

	const PREPARED_KEY CandidateKey{
		iCatalogRevision,
		EffectId,
		Build_ResourceSignature(*Document),
		nullptr == Projection ? string{} : Projection->Get_AdmissionTokenSha256()};
	PREWARM_ASSET_CACHE StagedSharedAssets;
	uint64_t iStagedFromGeneration = 0u;
	{
		const scoped_lock Lock(g_EffectRenderCacheMutex);
		iStagedFromGeneration = g_iPreparedCatalogGeneration;

		// 판단 1. g_pProductPrewarmSession의 멤버 SharedAssets에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (g_pPreparedDevice != pDevice.Get() || g_iPreparedCatalogRevision != iCatalogRevision ||
			nullptr == g_pProductPrewarmSession || g_pProductPrewarmSession->pDevice != pDevice.Get() ||
			g_pProductPrewarmSession->pContext != pContext.Get() ||
			g_pProductPrewarmSession->iCatalogRevision != iCatalogRevision ||
			g_pProductPrewarmSession->pMaterialProgramRegistry.get() != Registry.get())
		{
			strOutError = "Effect Product replacement has no matching prepared session.";
			return false;
		}

		StagedSharedAssets = g_pProductPrewarmSession->SharedAssets;
	}

	CEffectDocumentRenderer Loader(pDevice, pContext);
	shared_ptr<const PREPARED_DOCUMENT> Candidate;

	if (!Loader.Build_PreparedDocument(
			iCatalogRevision,
			EffectId,
			*Document,
			&StagedSharedAssets,
			Candidate,
			strOutError,
			nullptr,
			Projection,
			Document,
			Registry))
	{
		return false;
	}

	auto StagedSession = std::make_shared<PRODUCT_PREWARM_SESSION>();
	StagedSession->pDevice = pDevice.Get();
	StagedSession->pContext = pContext.Get();
	StagedSession->iCatalogRevision = iCatalogRevision;
	StagedSession->pMaterialProgramRegistry = Registry;
	StagedSession->SharedAssets = std::move(StagedSharedAssets);

	{
		const scoped_lock Lock(g_EffectRenderCacheMutex);

		if (g_iPreparedCatalogGeneration != iStagedFromGeneration || g_pPreparedDevice != pDevice.Get() ||
			g_iPreparedCatalogRevision != iCatalogRevision || nullptr == g_pProductPrewarmSession ||
			g_pProductPrewarmSession->pDevice != pDevice.Get() ||
			g_pProductPrewarmSession->pContext != pContext.Get() ||
			g_pProductPrewarmSession->iCatalogRevision != iCatalogRevision ||
			g_pProductPrewarmSession->pMaterialProgramRegistry.get() != Registry.get())
		{
			strOutError = "Effect Product prepared cache changed during replacement staging.";
			return false;
		}

		auto StagedDocuments = g_PreparedEffectDocuments;
		auto StagedByIdentity = g_PreparedEffectDocumentsByIdentity;

		// 판단 2. StagedDocuments에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 Iterator에 이어 받는다.
		for (auto Iterator = StagedDocuments.begin(); Iterator != StagedDocuments.end();)
		{
			if (Iterator->first.iCatalogRevision == iCatalogRevision && Iterator->first.strEffectAssetId == EffectId)
			{
				Iterator = StagedDocuments.erase(Iterator);
			}
			else
			{
				++Iterator;
			}
		}

		for (auto Iterator = StagedByIdentity.begin(); Iterator != StagedByIdentity.end();)
		{
			const shared_ptr<const PREPARED_DOCUMENT>& Prepared = Iterator->second;

			if (nullptr != Prepared && Prepared->iCatalogRevision == iCatalogRevision &&
				Prepared->strEffectAssetId == EffectId)
			{
				Iterator = StagedByIdentity.erase(Iterator);
			}
			else
			{
				++Iterator;
			}
		}

		// 판단 3. StagedDocuments의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!StagedDocuments.emplace(CandidateKey, Candidate).second ||
			!StagedByIdentity.emplace(Document.get(), Candidate).second)
		{
			strOutError = "Effect Product replacement candidate identity is duplicate.";
			return false;
		}

		g_PreparedEffectDocuments = std::move(StagedDocuments);
		g_PreparedEffectDocumentsByIdentity = std::move(StagedByIdentity);
		g_pProductPrewarmSession = std::move(StagedSession);
		++g_iPreparedCatalogGeneration;
		++g_iPreparedCatalogReplacementGeneration;
		++g_EffectRenderPrewarmProbe.iCatalogCommitCount;
		g_EffectRenderPrewarmProbe.iCatalogRevision = iCatalogRevision;
		g_EffectRenderPrewarmProbe.iMaterialProgramRegistryGeneration = Registry->Get_GenerationId();
		g_EffectRenderPrewarmProbe.iMaterialProgramBindingCount = static_cast<uint32_t>(Registry->Get_BindingCount());
		g_EffectRenderPrewarmProbe.iPreparedDocumentCount = static_cast<uint32_t>(g_PreparedEffectDocuments.size());
		g_EffectRenderPrewarmProbe.iMaterialProgramResolvedElementCount = 0u;

		for (const auto& [PreparedKey, PreparedEntry] : g_PreparedEffectDocuments)
		{
			(void)PreparedKey;

			// 판단 4. PreparedEntry의 참조를 얻은 경우에만 멤버 iMaterialProgramResolvedElementCount에 접근한다.
			if (nullptr != PreparedEntry)
			{
				g_EffectRenderPrewarmProbe.iMaterialProgramResolvedElementCount +=
					PreparedEntry->iMaterialProgramResolvedElementCount;
			}
		}
	}
	strOutError = "Replaced prepared Product Effect target " + EffectId + " for catalog revision " +
				  std::to_string(iCatalogRevision) + ".";

	return true;
}

// 입력 pPreparation와 EFFECT_RECONSTRUCTED_RUNTIME_SEAM::RENDERER, strOutError를 Boundary.Stage에 전달한다.
bool_t CEffectDocumentRenderer::Prepare_ReconstructedSourceRuntime(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	const EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
	string& strOutError)
{
	OutPrepared.reset();

	if (nullptr == pDevice || nullptr == pContext || nullptr == pPreparation ||
		nullptr == pPreparation->Get_Program() ||
		Document.strEffectAssetId != pPreparation->Get_Program()->strRuntimeCatalogAssetId ||
		nullptr == Acquire_RendererCore(pDevice, pContext))
	{
		strOutError = "Reconstructed source runtime prewarm identity is invalid.";
		return false;
	}

	CEffectReconstructedRuntimeBoundary Boundary;

	// 판단 1. 문서와 준비 객체의 이펙트 ID가 대응한 뒤에도 렌더러용 실행 조건을 확인한다. 다른 단계에서 준비된 프로그램을 이 렌더러가 그릴 수 있다고 가정하지 않는다.
	if (!Boundary.Stage(pPreparation, EFFECT_RECONSTRUCTED_RUNTIME_SEAM::RENDERER, strOutError))
	{
		return false;
	}

	PREWARM_ASSET_CACHE SharedAssets;
	CEffectDocumentRenderer Loader(pDevice, pContext);

	if (!Loader.Build_PreparedDocument(
			0u,
			Document.strEffectAssetId,
			Document,
			&SharedAssets,
			OutPrepared,
			strOutError,
			pPreparation))
	{
		return false;
	}

	// 판단 1-1. 준비본이 요청한 복구 프로그램을 소유하는지와 실제로 배치된 재질·지원하지 않는 요소의 수를 함께 본다.
	// 예상 구성과 다르면 예열 성공으로 보고할 수 없다.
	if (nullptr == OutPrepared || OutPrepared->pReconstructedRuntimePreparation.get() != pPreparation.get() ||
		OutPrepared->iReconstructedNeutralBaseCount != 0u || OutPrepared->iReconstructedOneLayerCount != 1u ||
		OutPrepared->iReconstructedMaterialEvaluatorCount != 28u || OutPrepared->iRuntimeMaterialV2Count != 18u ||
		OutPrepared->iArtistVisualV4Count != 10u || OutPrepared->iArtistVisualV4UnsupportedCount != 0u ||
		OutPrepared->iLegacyOccurrenceVisualSuppressedCount != 4u)
	{
		const uint32_t iNeutralCount = nullptr == OutPrepared ? 0u : OutPrepared->iReconstructedNeutralBaseCount;
		const uint32_t iOneLayerCount = nullptr == OutPrepared ? 0u : OutPrepared->iReconstructedOneLayerCount;
		const uint32_t iEvaluatorCount =
			nullptr == OutPrepared ? 0u : OutPrepared->iReconstructedMaterialEvaluatorCount;
		const uint32_t iRuntimeV2Count = nullptr == OutPrepared ? 0u : OutPrepared->iRuntimeMaterialV2Count;
		const uint32_t iArtistVisualV4Count = nullptr == OutPrepared ? 0u : OutPrepared->iArtistVisualV4Count;
		const uint32_t iArtistVisualV4UnsupportedCount =
			nullptr == OutPrepared ? 0u : OutPrepared->iArtistVisualV4UnsupportedCount;
		const uint32_t iLegacyOccurrenceVisualSuppressedCount =
			nullptr == OutPrepared ? 0u : OutPrepared->iLegacyOccurrenceVisualSuppressedCount;

		OutPrepared.reset();
		strOutError = "Reconstructed source runtime prewarm lost its immutable authority "
					  "or exact material evaluator denominator: neutral=" +
					  std::to_string(iNeutralCount) + ", oneLayer=" + std::to_string(iOneLayerCount) +
					  ", evaluator=" + std::to_string(iEvaluatorCount) +
					  ", runtimeV2=" + std::to_string(iRuntimeV2Count) +
					  ", artistVisualV4=" + std::to_string(iArtistVisualV4Count) +
					  ", artistVisualV4Unsupported=" + std::to_string(iArtistVisualV4UnsupportedCount) +
					  ", legacyVisualSuppressed=" + std::to_string(iLegacyOccurrenceVisualSuppressedCount) + ".";
		return false;
	}

	strOutError.clear();

	return true;
}

bool_t CEffectDocumentRenderer::Clone_ModelCueResources(
	const PREPARED_DOCUMENT& Prepared,
	unordered_map<string, MODEL_CUE_RESOURCE>& OutResources,
	string& strOutError) const
{
	unordered_map<string, MODEL_CUE_RESOURCE> Staged;

	for (const auto& [CueId, Prototype] : Prepared.ModelCuePrototypes)
	{
		// 판단 1. Prototype.pModel의 멤버 Clone에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == Prototype.pModel)
		{
			strOutError = "Prepared animated Model Cue prototype is missing: " + CueId;
			return false;
		}

		shared_ptr<Engine::CModel> Model;
		const auto cue = std::find_if(
			Prepared.ResourceDocument.ModelCues.begin(),
			Prepared.ResourceDocument.ModelCues.end(),
			[&](const auto& value)
			{
				return value.strCueId == CueId;
			});

		if (cue != Prepared.ResourceDocument.ModelCues.end() && cue->SourceMaterialProfile)
		{
			Engine::MODEL_ASSET_LOAD_DESC load;
			Engine::MODEL_MATERIAL_OVERRIDE material;

			// 판단 2. Engine::CModel::Create_MaterialVariant도 load를 사용하므로 먼저 Build_ModelLoadDescription의 결과를
			// 확인한다. 이 경우에는 false를 반환한다.
			if (!CActorCatalog::Build_ModelLoadDescription(cue->strModelAssetId, load, strOutError) ||
				!CWorldSequenceDocument::Build_MaterialOverride(*cue->SourceMaterialProfile, load.assetRoot, material))
			{
				return false;
			}

			load.materialOverrides = {std::move(material)};
			Model = Engine::CModel::Create_MaterialVariant(*Prototype.pModel, load);
		}
		else
		{
			Model = std::dynamic_pointer_cast<Engine::CModel>(Prototype.pModel->Clone(nullptr));
		}

		if (nullptr == Model)
		{
			strOutError = "Prepared animated Model Cue clone failed: " + CueId;
			return false;
		}

		Model->Set_Animation(Prototype.iAnimationIndex, false);

		if (!Model->Set_AnimTrackPosition(Prototype.iAnimationIndex, 0.f))
		{
			strOutError = "Prepared animated Model Cue reset failed: " + CueId;
			return false;
		}

		// Play_Animation reports whether a non-looping clip finished.  At the
		// reset position a valid clip therefore returns false; that is not a
		// staging failure.
		Model->Play_Animation(0.f);
		MODEL_CUE_RESOURCE Resource;
		Resource.pModel = Model;
		Resource.pMaterialResource = Prototype.pMaterialResource;
		Resource.iAnimationIndex = Prototype.iAnimationIndex;
		Resource.fTicksPerSecond = Prototype.fTicksPerSecond;
		Resource.fDurationSeconds = Prototype.fDurationSeconds;
		Staged.emplace(CueId, std::move(Resource));
	}

	OutResources = std::move(Staged);

	return true;
}

// Try_ResolveTrailBufferPointCapacity( Document, iRequiredTrailPoints, strOutError) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CEffectDocumentRenderer::Validate_PreparedInstanceBuffers(
	const EFFECT_DOCUMENT_DESC& Document, const PREPARED_DOCUMENT& Prepared, string& strOutError) const
{
	for (const EFFECT_MODEL_CUE_DESC& Cue : Document.ModelCues)
	{
		const auto Resource = Prepared.ModelCuePrototypes.find(Cue.strCueId);

		// 판단 1. Resource->second.fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (Resource == Prepared.ModelCuePrototypes.end() || !std::isfinite(Resource->second.fDurationSeconds) ||
			Resource->second.fDurationSeconds <= 0.f ||
			(!Cue.bLoop && !Cue.bHoldLastFrame && Cue.fDurationSeconds > Resource->second.fDurationSeconds + 0.001f))
		{
			strOutError = "Prepared Model Cue timing is invalid: " + Cue.strCueId;
			return false;
		}
	}

	uint32_t iRequiredTrailPoints = 0u;

	// 판단 2. Needs_ParticleInstanceBuffer도 Document를 사용하므로 먼저 Try_ResolveTrailBufferPointCapacity의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_ResolveTrailBufferPointCapacity(Document, iRequiredTrailPoints, strOutError))
	{
		return false;
	}

	if ((Needs_ParticleInstanceBuffer(Document) && nullptr == m_pParticleBuffer) ||
		(0u != iRequiredTrailPoints && nullptr == Prepared.pTrailBuffer) ||
		(0u == iRequiredTrailPoints && nullptr != Prepared.pTrailBuffer))
	{
		strOutError = "Prepared Effect mutable buffer contract does not match the Document.";
		return false;
	}

	return true;
}

bool_t CEffectDocumentRenderer::Bake_ReconstructedMaterialExecutionSnapshots(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const EFFECT_DOCUMENT_DESC& SourceDocument,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	unordered_map<string, EFFECT_MATERIAL_EXECUTION_DESC>& OutSnapshots,
	string& strOutError)
{
	OutSnapshots.clear();
	shared_ptr<const PREPARED_DOCUMENT> Prepared;

	// 판단 1. Staged.reserve도 SourceDocument를 사용하므로 먼저 Prepare_ReconstructedSourceRuntime의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Prepare_ReconstructedSourceRuntime(pDevice, pContext, pPreparation, SourceDocument, Prepared, strOutError) ||
		nullptr == Prepared)
	{
		return false;
	}

	CEffectDocumentRenderer Compiler(std::move(pDevice), std::move(pContext));
	unordered_map<string, EFFECT_MATERIAL_EXECUTION_DESC> Staged;
	Staged.reserve(SourceDocument.Elements.size());
	uint32_t iRuntimeMaterialV2Count = 0u;
	uint32_t iArtistVisualV4Count = 0u;

	for (const EFFECT_ELEMENT_DESC& Element : SourceDocument.Elements)
	{
		const auto ResourceIt = Prepared->ElementResources.find(Element.strElementId);

		// 판단 2. Prepared->ElementResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Element.strElementId.empty() || ResourceIt == Prepared->ElementResources.end())
		{
			strOutError = "Prepared reconstructed material has no source Element resource: " + Element.strElementId;
			return false;
		}

		EFFECT_MATERIAL_EXECUTION_DESC Snapshot;
		string strElementError;
		const bool_t bTyped =
			Compiler.Build_MaterialExecutionSnapshot(Element, ResourceIt->second, Snapshot, strElementError);

		if (!bTyped && !strElementError.empty())
		{
			strOutError = std::move(strElementError);
			return false;
		}

		if (!bTyped)
		{
			Snapshot = {};
		}
		else if (Snapshot.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::ARTIST_VISUAL_V4)
		{
			++iArtistVisualV4Count;
		}
		else if (
			Snapshot.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::RUNTIME_MATERIAL_V2 ||
			Snapshot.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::LOCAL_DECAL)
		{
			++iRuntimeMaterialV2Count;
		}
		else
		{
			strOutError = "Prepared reconstructed material selected an unsupported authored "
						  "backend: " +
						  Element.strElementId;
			return false;
		}

		// 판단 3. Staged의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Staged.emplace(Element.strElementId, std::move(Snapshot)).second)
		{
			strOutError = "Reconstructed material bake contains a duplicate Element ID: " + Element.strElementId;
			return false;
		}
	}

	if (Staged.size() != SourceDocument.Elements.size() || iRuntimeMaterialV2Count != 18u ||
		iArtistVisualV4Count != 10u)
	{
		strOutError =
			"Reconstructed material bake lost its typed denominator: elements=" + std::to_string(Staged.size()) +
			", runtimeMaterialV2=" + std::to_string(iRuntimeMaterialV2Count) +
			", artistVisualV4=" + std::to_string(iArtistVisualV4Count) + ".";
		return false;
	}

	OutSnapshots = std::move(Staged);
	strOutError.clear();

	return true;
}

// 입력 OutPrepared와 0u, pProjection->Get_EffectAssetId()를 Loader.Build_PreparedDocument에 전달한다.
bool_t CEffectDocumentRenderer::Prepare_VisualProgramDocument(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
	shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
	string& strOutError)
{
	OutPrepared.reset();

	if (nullptr == pDevice || nullptr == pContext || nullptr == pProjection || !pProjection->Is_Valid() ||
		pProjection->Get_EffectAssetId() != pProjection->Get_Document().strEffectAssetId ||
		nullptr == Acquire_RendererCore(pDevice, pContext))
	{
		strOutError = "Visual-program renderer prewarm identity is invalid.";
		return false;
	}

	PREWARM_ASSET_CACHE SharedAssets;
	CEffectDocumentRenderer Loader(pDevice, pContext);

	if (!Loader.Build_PreparedDocument(
			0u,
			pProjection->Get_EffectAssetId(),
			pProjection->Get_Document(),
			&SharedAssets,
			OutPrepared,
			strOutError,
			nullptr,
			pProjection))
	{
		return false;
	}

	// 판단 1. 원본 투영 자료로 렌더 문서를 준비한 후 반환된 자료의 자산과 준비 상태를 다시 대조한다. 생성 함수가 성공했어도 잘못된 문서에 연결된 결과는 사용할 수 없다.
	if (nullptr == OutPrepared || OutPrepared->pVisualProgramProjection.get() != pProjection.get())
	{
		OutPrepared.reset();
		strOutError = "Visual-program renderer prewarm lost its immutable token.";
		return false;
	}

	strOutError.clear();

	return true;
}

// 입력 pPreparation와 EFFECT_RECONSTRUCTED_RUNTIME_SEAM::RENDERER, strOutError를 Boundary.Stage에 전달한다.
bool_t CEffectDocumentRenderer::Prepare_ReconstructedSourceRuntimeWithVisualProgramAdapter(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
	shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
	string& strOutError)
{
	OutPrepared.reset();

	// 판단 1-1. 이 경로는 지정한 카탈로그 자산의 어댑터 패킷 투영을 사용한다.
	// 준비 프로그램·문서·장치 코어가 함께 맞아야 그 투영을 예열할 수 있다.
	if (nullptr == pDevice || nullptr == pContext || nullptr == pPreparation ||
		nullptr == pPreparation->Get_Program() || nullptr == pProjection || !pProjection->Is_Valid() ||
		pProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
		pProjection->Get_EffectAssetId() != pPreparation->Get_Program()->strRuntimeCatalogAssetId ||
		pProjection->Get_Document().strEffectAssetId != pProjection->Get_EffectAssetId() ||
		nullptr == Acquire_RendererCore(pDevice, pContext))
	{
		strOutError = "Reconstructed visual-adapter renderer prewarm identity is invalid.";
		return false;
	}

	CEffectReconstructedRuntimeBoundary Boundary;

	if (!Boundary.Stage(pPreparation, EFFECT_RECONSTRUCTED_RUNTIME_SEAM::RENDERER, strOutError))
	{
		return false;
	}

	PREWARM_ASSET_CACHE SharedAssets;
	CEffectDocumentRenderer Loader(pDevice, pContext);

	if (!Loader.Build_PreparedDocument(
			0u,
			pProjection->Get_EffectAssetId(),
			pProjection->Get_Document(),
			&SharedAssets,
			OutPrepared,
			strOutError,
			pPreparation,
			pProjection))
	{
		return false;
	}

	if (nullptr == OutPrepared || OutPrepared->pReconstructedRuntimePreparation.get() != pPreparation.get() ||
		OutPrepared->pVisualProgramProjection.get() != pProjection.get() ||
		0u == OutPrepared->iVisualProgramAdapterCount)
	{
		OutPrepared.reset();
		strOutError = "Reconstructed visual-adapter prewarm lost its immutable authorities.";
		return false;
	}

	strOutError.clear();

	return true;
}

// 호출 위치 · Find_ProductPrepared(Effect_Presentation.cpp)
// 렌더 캐시를 잠그고 문서 주소와 카탈로그 리비전으로 준비 결과를 조회한다. 재사용할 수 없으면 누락 횟수를 기록하고 nullptr를 반환한다.
shared_ptr<const Client::CEffectDocumentRenderer::PREPARED_DOCUMENT> CEffectDocumentRenderer::Find_Prepared(
	const uint64_t iCatalogRevision,
	const string& strEffectAssetId,
	const EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection,
	shared_ptr<const CEffectMaterialProgramRegistry> pMaterialProgramRegistry)
{
	const scoped_lock Lock(g_EffectRenderCacheMutex);
	++g_EffectRenderPrewarmProbe.iPreparedIdentityLookupCount;

	const auto Iterator = g_PreparedEffectDocumentsByIdentity.find(&Document);

	// 판단 1. g_PreparedEffectDocumentsByIdentity의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	// 판단 1-1. 캐시의 키가 같아도 원본 문서 포인터와 레지스트리 세대가 바뀔 수 있다.
	// 하나라도 어긋나면 조회 실패로 세고 이전 GPU 준비본을 넘기지 않는다.
	if (g_iPreparedCatalogRevision != iCatalogRevision || Iterator == g_PreparedEffectDocumentsByIdentity.end() ||
		nullptr == Iterator->second || Iterator->second->iCatalogRevision != iCatalogRevision ||
		Iterator->second->strEffectAssetId != strEffectAssetId ||
		Iterator->second->pCatalogDocumentIdentity != &Document ||
		Iterator->second->pImmutableDocument.get() != &Document ||
		Iterator->second->pMaterialProgramRegistry.get() != pMaterialProgramRegistry.get() ||
		(nullptr != pMaterialProgramRegistry &&
		 (pMaterialProgramRegistry->Get_CatalogRevision() != iCatalogRevision ||
		  Iterator->second->iMaterialProgramRegistryGeneration != pMaterialProgramRegistry->Get_GenerationId())) ||
		Iterator->second->pVisualProgramProjection.get() != pVisualProgramProjection.get())
	{
		++g_EffectRenderPrewarmProbe.iPreparedLookupMissCount;
		return nullptr;
	}

	return Iterator->second;
}

// pPrepared가 null인 경우 nullptr를 선택하고 그 밖에는 pPrepared->pPlaybackResources를 반환한다.
shared_ptr<const Client::CEffectPlayback::PREPARED_RESOURCES> CEffectDocumentRenderer::Get_PlaybackResources(
	const shared_ptr<const PREPARED_DOCUMENT>& pPrepared)
{
	return nullptr == pPrepared ? nullptr : pPrepared->pPlaybackResources;
}

// Probe에 iVectorFieldDiskLoadCount 값을 모아 결과로 반환한다.
Client::EFFECT_RENDER_PREWARM_PROBE CEffectDocumentRenderer::Get_PrewarmProbe()
{
	const scoped_lock Lock(g_EffectRenderCacheMutex);
	EFFECT_RENDER_PREWARM_PROBE Probe = g_EffectRenderPrewarmProbe;
	Probe.iVectorFieldDiskLoadCount = CEffectPlayback::Get_VectorFieldDiskLoadCount();

	return Probe;
}
NS_END

// 시험 대상 요소 ID로 실제 준비한 자원을 찾아 저작 텍스처 포맷을 수집한다. 성공했을 때만 OutFormats를 교체한다.
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
NS_BEGIN(Client)

bool_t CEffectDocumentRenderer::Read_AuthoredTextureFormatsForTests(
	const string_view strElementId, array<DXGI_FORMAT, 8u>& OutFormats, string& strOutError) const
{
	const ELEMENT_RESOURCE* pResource = Find_Resource(string(strElementId));

	// 판단 1. pResource의 멤버 Textures에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pResource)
	{
		strOutError = "Authored color-space fixture has no prepared Element.";
		return false;
	}

	array<DXGI_FORMAT, 8u> Formats{};

	for (size_t i = 0u; i < Formats.size(); ++i)
	{
		if (nullptr == pResource->Textures[i])
		{
			continue;
		}

		D3D11_SHADER_RESOURCE_VIEW_DESC Desc{};
		pResource->Textures[i]->GetDesc(&Desc);
		Formats[i] = Desc.Format;
	}

	OutFormats = Formats;
	strOutError.clear();

	return true;
}

// pDocument의 strEffectAssetId 값을 입력으로 사용한다.
bool_t CEffectDocumentRenderer::Prepare_UnboundMaterialProgramDocumentForTests(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument,
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection,
	shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
	string& strOutError)
{
	OutPrepared.reset();

	if (nullptr == pDevice || nullptr == pContext || nullptr == pDocument ||
		(nullptr != pVisualProgramProjection &&
		 (!pVisualProgramProjection->Is_Valid() ||
		  pVisualProgramProjection->Get_EffectAssetId() != pDocument->strEffectAssetId ||
		  pVisualProgramProjection->Get_DocumentShared().get() != pDocument.get())) ||
		nullptr == Acquire_RendererCore(pDevice, pContext))
	{
		strOutError = "Binding0 comparison preparation identity is invalid.";
		return false;
	}

	PREWARM_ASSET_CACHE SharedAssets;
	CEffectDocumentRenderer Loader(pDevice, pContext);

	// 판단 1. 미등록 테스트 자료를 읽는 경로에서도 실제 렌더 문서 준비 절차를 통과시킨다. 생성에 실패하면 구체적인 준비 오류를 우선하고 진단이 비어 있을 때만 보충한다.
	if (!Loader.Build_PreparedDocument(
			0u,
			pDocument->strEffectAssetId,
			*pDocument,
			&SharedAssets,
			OutPrepared,
			strOutError,
			nullptr,
			pVisualProgramProjection) ||
		nullptr == OutPrepared || 0u != OutPrepared->iCatalogRevision ||
		0u != OutPrepared->iMaterialProgramRegistryGeneration || nullptr != OutPrepared->pMaterialProgramRegistry ||
		0u != OutPrepared->iMaterialProgramResolvedElementCount)
	{
		OutPrepared.reset();

		if (strOutError.empty())
		{
			strOutError = "Binding0 comparison preparation admitted a registry Binding.";
		}

		return false;
	}

	strOutError.clear();

	return true;
}

// 검사에 필요한 D3D 장치·컨텍스트 및 준비 결과가 모두 있는지 확인하고 재질 프로그램 바인딩 전후 비교 결과를 오류 문자열과 함께 전달한다.
bool_t CEffectDocumentRenderer::Validate_MaterialProgramPreparedComparisonForTests(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const shared_ptr<const PREPARED_DOCUMENT>& pUnboundPrepared,
	const shared_ptr<const PREPARED_DOCUMENT>& pBoundPrepared,
	const string_view strElementId,
	string& strOutError)
{
	if (nullptr == pDevice || nullptr == pContext || nullptr == pUnboundPrepared || nullptr == pBoundPrepared ||
		strElementId.empty() || pUnboundPrepared->strEffectAssetId != pBoundPrepared->strEffectAssetId ||
		pUnboundPrepared->iResourceSignature != pBoundPrepared->iResourceSignature ||
		nullptr != pUnboundPrepared->pMaterialProgramRegistry ||
		0u != pUnboundPrepared->iMaterialProgramResolvedElementCount ||
		nullptr == pBoundPrepared->pMaterialProgramRegistry ||
		pBoundPrepared->iMaterialProgramResolvedElementCount == 0u)
	{
		strOutError = "Binding0/Binding1 prepared comparison identity is invalid.";
		return false;
	}

	const EFFECT_DOCUMENT_DESC& UnboundDocument = nullptr == pUnboundPrepared->pImmutableDocument
													  ? pUnboundPrepared->ResourceDocument
													  : *pUnboundPrepared->pImmutableDocument;
	const EFFECT_DOCUMENT_DESC& BoundDocument = nullptr == pBoundPrepared->pImmutableDocument
													? pBoundPrepared->ResourceDocument
													: *pBoundPrepared->pImmutableDocument;
	const auto FindElement = [strElementId](const EFFECT_DOCUMENT_DESC& Document)
	{
		return std::find_if(
			Document.Elements.begin(),
			Document.Elements.end(),
			[strElementId](const EFFECT_ELEMENT_DESC& Element)
			{
				return Element.strElementId == strElementId;
			});
	};
	const auto UnboundElement = FindElement(UnboundDocument);
	const auto BoundElement = FindElement(BoundDocument);
	const auto UnboundResource = pUnboundPrepared->ElementResources.find(string(strElementId));
	const auto BoundResource = pBoundPrepared->ElementResources.find(string(strElementId));

	// 판단 1. UnboundDocument.Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (UnboundElement == UnboundDocument.Elements.end() || BoundElement == BoundDocument.Elements.end() ||
		UnboundResource == pUnboundPrepared->ElementResources.end() ||
		BoundResource == pBoundPrepared->ElementResources.end() ||
		nullptr != UnboundResource->second.pMaterialProgramBinding ||
		nullptr == BoundResource->second.pMaterialProgramBinding)
	{
		strOutError = "Binding0/Binding1 occurrence resource closure is invalid.";
		return false;
	}

	CEffectDocumentRenderer Compiler(std::move(pDevice), std::move(pContext));
	EFFECT_MATERIAL_EXECUTION_DESC UnboundSnapshot;
	EFFECT_MATERIAL_EXECUTION_DESC BoundSnapshot;

	// 판단 1-1. 결합 전후의 실행 패킷을 같은 컴파일러로 만들어 인라인 원본과 비트 단위로 대조한다.
	// 하나라도 만들지 못하거나 바인딩에서 값이 바뀌면 비교가 실패한다.
	if (!Compiler
			 .Build_MaterialExecutionSnapshot(*UnboundElement, UnboundResource->second, UnboundSnapshot, strOutError) ||
		!Compiler.Build_MaterialExecutionSnapshot(*BoundElement, BoundResource->second, BoundSnapshot, strOutError) ||
		!CEffectMaterialProgramRegistry::Is_ExecutionBitExact(
			UnboundElement->Material.Execution,
			BoundElement->Material.Execution) ||
		!CEffectMaterialProgramRegistry::Is_ExecutionBitExact(UnboundSnapshot, BoundSnapshot) ||
		!CEffectMaterialProgramRegistry::Is_ExecutionBitExact(
			BoundResource->second.pMaterialProgramBinding->Execution,
			BoundSnapshot))
	{
		if (strOutError.empty())
		{
			strOutError = "Binding0/Binding1 execution packet or prepared snapshot diverged.";
		}

		return false;
	}

	strOutError.clear();

	return true;
}

// OutProbe를 초기화하고 지정한 모델 큐에서 원형과 복제본의 실제 애니메이션 길이·트랙 진행값을 측정한다.
bool_t CEffectDocumentRenderer::Probe_ModelCueCloneAnimationForTests(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const shared_ptr<const PREPARED_DOCUMENT>& pPrepared,
	const string_view strCueId,
	const string_view strWitnessBoneName,
	EFFECT_MODEL_CUE_ANIMATION_PROBE& OutProbe,
	string& strOutError)
{
	OutProbe = {};

	if (nullptr == pDevice || nullptr == pContext || nullptr == pPrepared || strCueId.empty() ||
		strWitnessBoneName.empty())
	{
		strOutError = "Model Cue clone animation probe identity is invalid.";
		return false;
	}

	const EFFECT_DOCUMENT_DESC& Document =
		nullptr == pPrepared->pImmutableDocument ? pPrepared->ResourceDocument : *pPrepared->pImmutableDocument;
	const auto Cue = std::find_if(
		Document.ModelCues.begin(),
		Document.ModelCues.end(),
		[strCueId](const EFFECT_MODEL_CUE_DESC& Candidate)
		{
			return Candidate.strCueId == strCueId;
		});
	const string CueId(strCueId);
	const auto Prototype = pPrepared->ModelCuePrototypes.find(CueId);

	// 판단 1. Document.ModelCues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Cue == Document.ModelCues.end() || !Cue->bHoldLastFrame || Prototype == pPrepared->ModelCuePrototypes.end() ||
		nullptr == Prototype->second.pModel)
	{
		strOutError = "Hold-last Model Cue prototype is unavailable for the animation probe: " + CueId;
		return false;
	}

	CEffectDocumentRenderer Renderer(std::move(pDevice), std::move(pContext));
	unordered_map<string, MODEL_CUE_RESOURCE> Clones;

	if (!Renderer.Clone_ModelCueResources(*pPrepared, Clones, strOutError))
	{
		return false;
	}

	const auto Clone = Clones.find(CueId);

	if (Clone == Clones.end() || nullptr == Clone->second.pModel)
	{
		strOutError = "Model Cue clone is unavailable for the animation probe: " + CueId;
		return false;
	}

	const MODEL_CUE_RESOURCE& PrototypeResource = Prototype->second;
	const MODEL_CUE_RESOURCE& CloneResource = Clone->second;
	OutProbe.fPrototypeDurationSeconds = PrototypeResource.fDurationSeconds;
	OutProbe.fCloneDurationSeconds = CloneResource.fDurationSeconds;

	// 판단 2. PrototypeResource.fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(PrototypeResource.fDurationSeconds) || PrototypeResource.fDurationSeconds <= 0.f ||
		!std::isfinite(CloneResource.fDurationSeconds) || CloneResource.fDurationSeconds <= 0.f ||
		std::fabs(PrototypeResource.fDurationSeconds - CloneResource.fDurationSeconds) > 0.00001f ||
		!std::isfinite(CloneResource.fTicksPerSecond) || CloneResource.fTicksPerSecond <= 0.f)
	{
		strOutError = "Model Cue clone did not preserve finite clip timing: " + CueId;
		return false;
	}

	Engine::CModel& Model = *CloneResource.pModel;
	const string WitnessBoneName(strWitnessBoneName);

	if (!Model.Has_Bone(WitnessBoneName.c_str()))
	{
		strOutError = "Model Cue animation witness bone is unavailable: " + WitnessBoneName;
		return false;
	}

	if (!Model.Set_AnimTrackPosition(CloneResource.iAnimationIndex, 0.f))
	{
		strOutError = "Model Cue animation probe could not reset its track: " + CueId;
		return false;
	}

	Model.Play_Animation(0.f);
	float4x4_t StartBone{};

	XMStoreFloat4x4(&StartBone, Model.Get_BoneMatrix(WitnessBoneName.c_str()));

	const f32_t fMidAnimationSeconds = 0.5f * (std::min)(Cue->fDurationSeconds, CloneResource.fDurationSeconds);
	const f32_t fExpectedMidTrackTicks = fMidAnimationSeconds * CloneResource.fTicksPerSecond;

	if (!std::isfinite(fExpectedMidTrackTicks) || fExpectedMidTrackTicks <= 0.f ||
		!Model.Set_AnimTrackPosition(CloneResource.iAnimationIndex, fExpectedMidTrackTicks))
	{
		strOutError = "Model Cue animation probe could not advance its track: " + CueId;
		return false;
	}

	Model.Play_Animation(0.f);
	f32_t fMidTrackPosition = 0.f;
	f32_t fTrackDuration = 0.f;

	if (!Model.Get_AnimationProgress(CloneResource.iAnimationIndex, fMidTrackPosition, fTrackDuration))
	{
		strOutError = "Model Cue animation probe could not read its track: " + CueId;
		return false;
	}

	if (!std::isfinite(fMidTrackPosition) || !std::isfinite(fTrackDuration) || fTrackDuration <= 0.f)
	{
		strOutError = "Model Cue animation probe read non-finite track timing: " + CueId;
		return false;
	}

	OutProbe.fMidTrackPositionTicks = fMidTrackPosition;
	OutProbe.fTrackDurationTicks = fTrackDuration;
	float4x4_t MidBone{};

	XMStoreFloat4x4(&MidBone, Model.Get_BoneMatrix(WitnessBoneName.c_str()));

	for (size_t iRow = 0u; iRow < 4u; ++iRow)
	{
		for (size_t iColumn = 0u; iColumn < 4u; ++iColumn)
		{
			if (!std::isfinite(StartBone.m[iRow][iColumn]) || !std::isfinite(MidBone.m[iRow][iColumn]))
			{
				strOutError = "Model Cue animation witness matrix is non-finite: " + WitnessBoneName;
				return false;
			}

			OutProbe.fWitnessBoneMaximumDelta =
				(std::max)(OutProbe.fWitnessBoneMaximumDelta,
						   std::fabs(StartBone.m[iRow][iColumn] - MidBone.m[iRow][iColumn]));
		}
	}

	const f32_t fExpectedTailTrackTicks =
		(std::min)(Cue->fDurationSeconds, CloneResource.fDurationSeconds) * CloneResource.fTicksPerSecond;

	if (!Model.Set_AnimTrackPosition(CloneResource.iAnimationIndex, fExpectedTailTrackTicks))
	{
		strOutError = "Model Cue animation probe could not clamp its tail: " + CueId;
		return false;
	}

	Model.Play_Animation(0.f);

	// 판단 2-1. 복제 모델의 중간·끝 트랙 위치가 기대 시각에 이르고 증거 본도 움직여야 한다.
	// 재생 진행이나 끝에서의 고정이 관찰되지 않으면 애니메이션 검사를 실패시킨다.
	if (!Model.Get_AnimationProgress(CloneResource.iAnimationIndex, OutProbe.fTailTrackPositionTicks, fTrackDuration) ||
		!std::isfinite(OutProbe.fTailTrackPositionTicks) || !std::isfinite(fTrackDuration) || fTrackDuration <= 0.f ||
		std::fabs(OutProbe.fMidTrackPositionTicks - fExpectedMidTrackTicks) > 0.001f ||
		std::fabs(OutProbe.fTailTrackPositionTicks - fExpectedTailTrackTicks) > 0.001f ||
		std::fabs(OutProbe.fTrackDurationTicks - fTrackDuration) > 0.001f ||
		OutProbe.fWitnessBoneMaximumDelta <= 0.0001f)
	{
		strOutError = "Model Cue clone animation did not advance or clamp as authored: " + CueId;
		return false;
	}

	strOutError.clear();

	return true;
}

NS_END

#endif

NS_BEGIN(Client)
// g_PreparedEffectDocuments, g_PreparedEffectDocumentsByIdentity, g_EffectRendererCores에 보관한 항목을 비운다. g_pProductPrewarmSession의 참조를 해제한다.
void CEffectDocumentRenderer::Clear_Prepared_Catalog()
{
	const scoped_lock Lock(g_EffectRenderCacheMutex);
	g_PreparedEffectDocuments.clear();
	g_PreparedEffectDocumentsByIdentity.clear();
	g_pProductPrewarmSession.reset();
	g_EffectRendererCores.clear();
	g_EffectRendererCoreFailures.clear();
	g_pPreparedDevice = nullptr;
	g_iPreparedCatalogRevision = 0u;
	++g_iPreparedCatalogGeneration;
	++g_iPreparedCatalogReplacementGeneration;
	g_EffectRenderPrewarmProbe.iCatalogRevision = 0u;
	g_EffectRenderPrewarmProbe.iMaterialProgramRegistryGeneration = 0u;
	g_EffectRenderPrewarmProbe.iPreparedDocumentCount = 0u;
	g_EffectRenderPrewarmProbe.iMaterialProgramBindingCount = 0u;
	g_EffectRenderPrewarmProbe.iMaterialProgramResolvedElementCount = 0u;
}
NS_END
