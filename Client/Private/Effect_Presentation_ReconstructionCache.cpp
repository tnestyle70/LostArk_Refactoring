#include "Effect_Presentation_Internal.h"

// 복원된 문서와 준비한 렌더링 리소스를 같은 세대에서 재사용한다.
NS_BEGIN(EffectPresentationPrivate)

// 대표 호출 위치 · Resolve_Artist31470Cache
// 0u 값을 인자 iOutVisibleElementCount에 기록한다.
bool_t Validate_Artist31470CoreDocument(
	const Client::EFFECT_DOCUMENT_DESC& Document, uint32_t& iOutVisibleElementCount, string& strOutStatus)
{
	iOutVisibleElementCount = 0u;

	if (Document.strEffectAssetId != RECONSTRUCTED_ARTIST_31470_ASSET_ID ||
		Document.Elements.size() != RECONSTRUCTED_ARTIST_31470_ELEMENT_COUNT)
	{
		strOutStatus = "Artist Core F cache document identity/count is invalid.";
		return false;
	}

	constexpr size_t RENDERER_COUNT = static_cast<size_t>(Client::EFFECT_RENDERER_TYPE::END);
	array<uint32_t, RENDERER_COUNT> VisibleByRenderer{};
	array<uint32_t, RENDERER_COUNT> HiddenByRenderer{};

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		const size_t iRenderer = static_cast<size_t>(Element.Renderer.eType);

		// 판단 1. 렌더러 종류가 집계 배열 범위에 있는 요소만 기준 수에 더한다. 표시된 요소와 정확한 Core 범위를 따로 세어 누락된 요소를 알아낸다.
		if (iRenderer >= RENDERER_COUNT)
		{
			strOutStatus = "Artist Core F cache document has an invalid renderer family.";
			return false;
		}

		if (Element.bVisible)
		{
			++VisibleByRenderer[iRenderer];
			++iOutVisibleElementCount;
		}
		else
		{
			++HiddenByRenderer[iRenderer];
		}
	}

	const auto VisibleCount = [&VisibleByRenderer](const Client::EFFECT_RENDERER_TYPE eRenderer)
	{
		return VisibleByRenderer[static_cast<size_t>(eRenderer)];
	};
	const auto HiddenCount = [&HiddenByRenderer](const Client::EFFECT_RENDERER_TYPE eRenderer)
	{
		return HiddenByRenderer[static_cast<size_t>(eRenderer)];
	};
	const bool_t bExactCoreScope = iOutVisibleElementCount == RECONSTRUCTED_ARTIST_31470_VISIBLE_ELEMENT_COUNT &&
								   VisibleCount(Client::EFFECT_RENDERER_TYPE::MESH_PARTICLE) == 13u &&
								   VisibleCount(Client::EFFECT_RENDERER_TYPE::SPRITE_PARTICLE) == 16u &&
								   VisibleCount(Client::EFFECT_RENDERER_TYPE::DECAL_PARTICLE) == 3u &&
								   VisibleCount(Client::EFFECT_RENDERER_TYPE::CASCADE_RIBBON) == 1u &&
								   HiddenCount(Client::EFFECT_RENDERER_TYPE::LIGHT_PARTICLE) == 1u &&
								   HiddenCount(Client::EFFECT_RENDERER_TYPE::SCREEN_POST) == 1u;
	uint32_t iVisibleCoreCount = 0u;
	uint32_t iHiddenDeferredCount = 0u;

	if (bExactCoreScope)
	{
		iVisibleCoreCount = VisibleCount(Client::EFFECT_RENDERER_TYPE::MESH_PARTICLE) +
							VisibleCount(Client::EFFECT_RENDERER_TYPE::SPRITE_PARTICLE) +
							VisibleCount(Client::EFFECT_RENDERER_TYPE::DECAL_PARTICLE) +
							VisibleCount(Client::EFFECT_RENDERER_TYPE::CASCADE_RIBBON);
		iHiddenDeferredCount = HiddenCount(Client::EFFECT_RENDERER_TYPE::LIGHT_PARTICLE) +
							   HiddenCount(Client::EFFECT_RENDERER_TYPE::SCREEN_POST);
	}

	const uint32_t iHiddenElementCount = static_cast<uint32_t>(Document.Elements.size()) - iOutVisibleElementCount;

	if (!bExactCoreScope || iVisibleCoreCount != iOutVisibleElementCount || iHiddenDeferredCount != iHiddenElementCount)
	{
		strOutStatus = "Artist Core F cache document is not the exact 33 core/2 deferred scope.";
		return false;
	}

	return true;
}

// 호출 위치 · CEffectPresentationService::Prepare_ReconstructedArtist31470
// 복원 도화가 31470 캐시의 세대 번호를 갱신하면서 정수 상한에 도달한 경우를 처리한다.
uint64_t PRODUCT_PREPARATION_STATE::Next_Artist31470CacheGeneration()
{
	if (iReconstructedArtist31470CacheGeneration == (numeric_limits<uint64_t>::max)())
	{
		return 0u;
	}

	return ++iReconstructedArtist31470CacheGeneration;
}

// 대표 호출 위치 · CEffectPresentationService::Prepare_ReconstructedArtist31470
// 입력 Document와 OutProjection, strOutStatus를 Client::CEffectVisualProgramCorpusCodec::Create_DocumentProjection에 전달한다.
bool_t Create_Artist31470VisualAdapterProjection(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& OutProjection,
	string& strOutStatus)
{
	OutProjection.reset();

	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_CORPUS> pCorpus =
		Client::CEffectCatalog::Find_VisualProgramCorpus();
	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM> pProgram =
		Client::CEffectCatalog::Find_VisualProgram(string(RECONSTRUCTED_ARTIST_31470_ASSET_ID));

	if (nullptr == pCorpus || nullptr == pProgram ||
		pProgram->eProjectionKind != Client::EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
		Document.strEffectAssetId != RECONSTRUCTED_ARTIST_31470_ASSET_ID)
	{
		strOutStatus = "Artist Core F visual adapter Program identity is unavailable.";
		return false;
	}

	// 판단 1. 지정 프로그램으로부터 투영을 실제로 생성해야 어댑터를 넘긴다. 세부 오류가 없을 때만 여기서 생성 단계의 실패 이유를 채운다.
	if (!Client::CEffectVisualProgramCorpusCodec::Create_DocumentProjection(
			*pCorpus,
			Document,
			OutProjection,
			strOutStatus) ||
		nullptr == OutProjection || !OutProjection->Is_Valid() ||
		OutProjection->Get_ProjectionKind() != Client::EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
		OutProjection->Get_EffectAssetId() != RECONSTRUCTED_ARTIST_31470_ASSET_ID ||
		OutProjection->Get_ProgramSha256() != pProgram->strProgramSha256 || OutProjection->Get_AdmittedRows().empty())
	{
		OutProjection.reset();

		if (strOutStatus.empty())
		{
			strOutStatus = "Artist Core F visual adapter projection identity is invalid.";
		}

		return false;
	}

	return true;
}

// 호출 위치 · Resolve_Artist31470Cache (반환값을 Identity에 저장)
// 반환할 Identity의 iGeneration에 Cache.iGeneration를 기록한다. eVisualScope에는 Cache.eVisualScope를 대응시킨다.
Client::EFFECT_ARTIST_31470_CACHE_IDENTITY Build_Artist31470CacheIdentity(
	const RECONSTRUCTED_SOURCE_RUNTIME_CACHE& Cache)
{
	Client::EFFECT_ARTIST_31470_CACHE_IDENTITY Identity;
	Identity.iGeneration = Cache.iGeneration;
	Identity.iPreparationIdentity = reinterpret_cast<uintptr_t>(Cache.pPreparation.get());
	Identity.iDocumentIdentity = reinterpret_cast<uintptr_t>(Cache.pDocument.get());
	Identity.iPreparedDocumentIdentity = reinterpret_cast<uintptr_t>(Cache.pPrepared.get());
	Identity.eVisualScope = Cache.eVisualScope;
	Identity.iDocumentElementCount =
		nullptr == Cache.pDocument ? 0u : static_cast<uint32_t>(Cache.pDocument->Elements.size());
	Identity.iVisibleElementCount = Cache.iVisibleElementCount;

	if (nullptr != Cache.pPreparation && nullptr != Cache.pPreparation->Get_CatalogEntry())
	{
		Identity.iCatalogRevision = Cache.pPreparation->Get_CatalogEntry()->Get_Identity().iCatalogRevision;
	}

	return Identity;
}

// 대표 호출 위치 · Attach_Artist31470CoreCache
// iVisibleElementCount 값이 Cache.iVisibleElementCount와 다른 경우 false를 반환한다. OutCache.pPreparation에 Cache.pPreparation 값을 기록한다.
bool_t PRODUCT_PREPARATION_STATE::Resolve_Artist31470Cache(
	const shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW& OutCache,
	string& strOutStatus)
{
	OutCache = {};

	const shared_ptr<const Client::EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> pCurrentEntry =
		Client::CEffectCatalog::Find_RuntimeProgramEntry(string(RECONSTRUCTED_ARTIST_31470_ASSET_ID));
	const auto& Cache = ReconstructedArtist31470;
	const shared_ptr<const Client::EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> pCachedEntry =
		nullptr == Cache.pPreparation ? nullptr : Cache.pPreparation->Get_CatalogEntry();
	const shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram =
		nullptr == Cache.pPreparation ? nullptr : Cache.pPreparation->Get_Program();
	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM> pVisualProgram =
		Client::CEffectCatalog::Find_VisualProgram(string(RECONSTRUCTED_ARTIST_31470_ASSET_ID));

	// 판단 1-1. 카탈로그 조회 결과부터 프로그램·투영·문서·준비본까지 같은 캐시 세대에서 왔는지 확인한다.
	// 시각 범위와 실행/제품 권한이 다르면 공유 대상을 쓰지 않는다.
	if (nullptr == pCurrentEntry || nullptr == Cache.pPreparation || nullptr == Cache.pDocument ||
		nullptr == Cache.pVisualProjection || nullptr == Cache.pPrepared || nullptr == pVisualProgram ||
		nullptr == pCachedEntry || nullptr == pProgram || pCachedEntry.get() != pCurrentEntry.get() ||
		pCachedEntry->Get_Program().get() != pProgram.get() ||
		pCachedEntry->Get_Identity().strEffectAssetId != RECONSTRUCTED_ARTIST_31470_ASSET_ID ||
		pCachedEntry->Get_Identity().iCatalogRevision == 0u || !Cache.pVisualProjection->Is_Valid() ||
		Cache.pVisualProjection->Get_ProjectionKind() !=
			Client::EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
		Cache.pVisualProjection->Get_EffectAssetId() != RECONSTRUCTED_ARTIST_31470_ASSET_ID ||
		Cache.pVisualProjection->Get_ProgramSha256() != pVisualProgram->strProgramSha256 ||
		Cache.pVisualProjection->Get_DocumentShared().get() != Cache.pDocument.get() ||
		Cache.eVisualScope != RECONSTRUCTED_ARTIST_31470_VISUAL_SCOPE || Cache.iGeneration == 0u ||
		(nullptr != pExpectedPreparation && pExpectedPreparation.get() != Cache.pPreparation.get()) ||
		pProgram->Admission.bRuntimeExecution || pProgram->Admission.bProduct)
	{
		strOutStatus = "Artist Core F shared cache identity/provenance is invalid.";
		return false;
	}

	uint32_t iVisibleElementCount = 0u;

	if (!Validate_Artist31470CoreDocument(*Cache.pDocument, iVisibleElementCount, strOutStatus))
	{
		return false;
	}

	if (iVisibleElementCount != Cache.iVisibleElementCount)
	{
		strOutStatus = "Artist Core F shared cache scope provenance changed.";
		return false;
	}

	const Client::EFFECT_ARTIST_31470_CACHE_IDENTITY Identity = Build_Artist31470CacheIdentity(Cache);

	if (Identity.iPreparationIdentity == 0u || Identity.iDocumentIdentity == 0u ||
		Identity.iPreparedDocumentIdentity == 0u ||
		Identity.iDocumentElementCount != RECONSTRUCTED_ARTIST_31470_ELEMENT_COUNT ||
		Identity.iVisibleElementCount != RECONSTRUCTED_ARTIST_31470_VISIBLE_ELEMENT_COUNT)
	{
		strOutStatus = "Artist Core F shared cache pointer/count identity is invalid.";
		return false;
	}

	OutCache.pPreparation = Cache.pPreparation;
	OutCache.pDocument = Cache.pDocument;
	OutCache.pVisualProjection = Cache.pVisualProjection;
	OutCache.pPrepared = Cache.pPrepared;
	OutCache.Identity = Identity;

	return true;
}

// 대표 호출 위치 · CEffectPresentationService::Stage_ReconstructedArtist31470Preview
// Identity 값을 LastArtist31470ToolPreviewConsumption에 기록한다.
void PRODUCT_PREPARATION_STATE::Record_Artist31470ToolPreviewConsumption(
	const Client::EFFECT_ARTIST_31470_CACHE_IDENTITY& Identity)
{
	LastArtist31470ToolPreviewConsumption = Identity;

	if (iArtist31470ToolPreviewConsumeCount != (numeric_limits<uint64_t>::max)())
	{
		++iArtist31470ToolPreviewConsumeCount;
	}
}

// 호출 위치 · CEffectPresentationService::Spawn_ReconstructedArtist31470
// Identity 값을 LastArtist31470GameplayConsumption에 기록한다.
void PRODUCT_PREPARATION_STATE::Record_Artist31470GameplayConsumption(
	const Client::EFFECT_ARTIST_31470_CACHE_IDENTITY& Identity)
{
	LastArtist31470GameplayConsumption = Identity;

	if (iArtist31470GameplayConsumeCount != (numeric_limits<uint64_t>::max)())
	{
		++iArtist31470GameplayConsumeCount;
	}
}

// 대표 호출 위치 · CEffectPresentationService::Spawn_ReconstructedArtist31470 (pExpectedPreparation에 Cache.pPreparation 전달)
// pObject가 null인 경우 false를 반환한다. Cache.Identity 값을 인자 OutIdentity에 기록한다.
bool_t PRODUCT_PREPARATION_STATE::Attach_Artist31470CoreCache(
	const shared_ptr<Client::CEffectObject>& pObject,
	const shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
	Client::EFFECT_ARTIST_31470_CACHE_IDENTITY& OutIdentity,
	string& strOutStatus)
{
	OutIdentity = {};

	// 판단 1. pObject의 멤버 Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pObject)
	{
		strOutStatus = "Artist Core F cache attach object is invalid.";
		return false;
	}

	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cache;

	if (!Resolve_Artist31470Cache(pExpectedPreparation, Cache, strOutStatus))
	{
		return false;
	}

	if (!Cache.Identity.Is_ExactCoreScope())
	{
		strOutStatus = "Artist Core F cache attach scope identity is invalid.";
		return false;
	}

	if (!pObject->Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			Cache.pVisualProjection,
			Cache.pPrepared,
			Cache.pPreparation,
			strOutStatus))
	{
		return false;
	}

	if (pObject->Get_ReconstructedRuntimePreparation().get() != Cache.pPreparation.get())
	{
		strOutStatus = "Artist Core F object/cache preparation identity diverged.";
		return false;
	}

	OutIdentity = Cache.Identity;

	return true;
}

NS_END
