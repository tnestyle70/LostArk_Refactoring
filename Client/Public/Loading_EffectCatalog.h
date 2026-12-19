#pragma once

#include "Client_Defines.h"
#include "EffectDataFormat.h"
#include "Effect_ComponentDocument.h"
#include "Effect_RuntimeAuthority.h"

NS_BEGIN(LostArk::Shared)
enum class CHARACTER_CLASS_ID : uint8_t;
NS_END

NS_BEGIN(Client)

NS_BEGIN(EffectCatalogSource)
struct DIRECT_AUTHORED_RUNTIME_SOURCE;
NS_END

struct EFFECT_OCCURRENCE_TUNING_DOCUMENT;
struct EFFECT_VISUAL_PROGRAM;
struct EFFECT_VISUAL_PROGRAM_CORPUS;
struct EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION;
struct EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING;
class CEffectMaterialProgramRegistry;
struct EFFECT_PRODUCT_LOAD_SOURCE_LEASE;

// 메인 스레드가 등록 항목을 고정한다. 작업자는 해당 판본의 파일명과 원문 지문으로만 게시본을 읽는다.
struct EFFECT_PRODUCT_LOAD_STAGE_REQUEST final
{
	uint64_t iCatalogRevision = 0u;
	string strEffectAssetId;
	std::filesystem::path DocumentPath;
	shared_ptr<const EffectCatalogSource::DIRECT_AUTHORED_RUNTIME_SOURCE> pSourceRegistrationIdentity;
	shared_ptr<const EFFECT_DOCUMENT_DESC> pExpectedDocument;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pExpectedVisualProjection;
	shared_ptr<const CEffectMaterialProgramRegistry> pMaterialProgramRegistry;
	shared_ptr<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING> pScreenOverlayBinding;
	// 작업자가 게시본을 읽기 전용으로 잠근 동안 기록한 바이너리 크기와 수정 시각이다.
	std::uintmax_t iSourceByteCount = 0u;
	std::filesystem::file_time_type SourceWriteTime{};
};

// Loading_EffectCatalog.cpp의 CEffectCatalog::Stage_ProductLoadTarget에서 참조하는 자료형이다.
struct EFFECT_PRODUCT_LOAD_STAGE_RESULT final
{
	EFFECT_PRODUCT_LOAD_STAGE_REQUEST Request;
	shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProjection;
	shared_ptr<const EFFECT_PRODUCT_LOAD_SOURCE_LEASE> pSourceReadLease;
};

/* Owner-thread proof of the exact catalog identities published by one Loading
   commit.  A later composite-transaction failure may use this receipt to erase
   only the document/projection inserted by that commit.  Reused pre-existing
   identities are recorded but are never rollback targets. */
class EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT& operator=(const EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&) = delete;
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT& operator=(EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&& Other) noexcept;

	bool Has_NewPublication() const;

private:
	friend class CEffectCatalog;

	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Commit_ProductLoadStage
	bool Is_Valid() const;
	// 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Rollback_ProductLoadStage
	void Invalidate() noexcept;

	shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT> m_pResult;
	string m_strPreviousCatalogStatus;
	bool m_bPublishedNewDocument = false;

public:
	// EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT(const EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&) = delete;
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT(EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&& Other) noexcept;
};

// Loading_Effect.cpp의 CLoading_Effect::Run_ProductPreparationWorker에서 참조하는 자료형이다.
struct EFFECT_PRODUCT_LOAD_STAGE_BATCH final
{
	vector<EFFECT_PRODUCT_LOAD_STAGE_REQUEST> Targets;
};

// Loading_EffectCatalog.cpp의 EffectCatalogSource::Stage_SourceScreenOverlayBinding에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SCREEN_OVERLAY_RESOURCE_IDENTITY final
{
	uint64_t iByteCount = 0u;
	string strAssetId;
	string strSha256;
};

// Loading_EffectCatalog.cpp의 EffectCatalogSource::Stage_SourceScreenOverlayBinding에서 지역 선언에 쓰고, CEffectCatalog::Stage_DebugDirectAuthoredRegistration에서 매개변수로 받는다.
struct EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING final
{
	uint64_t iByteCount = 0u;
	string strEffectAssetId;
	string strPresentationId;
	string strSha256;
	string strUtf8Json;
	vector<EFFECT_SCREEN_OVERLAY_RESOURCE_IDENTITY> Resources;
};

// Loading_EffectCatalog.cpp의 CEffectReconstructedRuntimeBoundary::Stage에서 지역 선언에 쓰고, Effect_ReconstructedExecution.cpp의 Compile_Program에서 매개변수로 받는다.
struct EFFECT_RUNTIME_PROGRAM_CATALOG_IDENTITY final
{
	uint64_t iCatalogRevision = 0u;
	uint32_t iArtifactRevision = 0u;
	uint32_t iProgramVersion = 0u;
	uint32_t iInputArtifactCount = 0u;
	uint64_t iCandidateByteCount = 0u;
	string strEffectAssetId;
	string strCompilerRevision;
	string strCandidateBuilderCommitId;
	string strCandidateBuilderTreeId;
	string strCandidateBlobId;
	string strProgramId;
	string strProgramSha256;
	string strCandidateRawSha256;
	string strResourceBindingHash;
	string strInputArtifactsOrderedSha256;
	string strReconstructedRuntimeProgramSha256;
	string strPublishReceiptSha256;
	uint32_t iRenderResourceSidecarFormatVersion = 0u;
	uint64_t iRenderResourceSidecarByteCount = 0u;
	string strRenderResourceSidecarSchema;
	string strRenderResourceAuthorityId;
	string strRenderResourceSidecarDecisionProjectionSha256;
	string strRenderResourceSidecarReceiptSha256;
	string strRenderResourceSidecarRawSha256;
	string strRenderResourceAuthorityLinkSha256;
	string strRenderResourcePublishReceiptSha256;
	uint32_t iOccurrenceTuningEntryCount = 0u;
	string strOccurrenceTuningSourcePath;
	string strOccurrenceTuningSha256;
};

// Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_ReconstructedDiagnostic에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_DDS_SRV_IDENTITY final
{
	DXGI_FORMAT eFormat = DXGI_FORMAT_UNKNOWN;
	D3D11_SRV_DIMENSION eViewDimension = D3D11_SRV_DIMENSION_UNKNOWN;
	uint32_t iMostDetailedMip = 0u;
	uint32_t iMipLevels = 0u;
	string strFormatName;
	string strViewDimensionName;
	string strColorSpace;
};

// EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY가 TextureResourcesById의 키와 값 사이 대응을 보관할 때 사용하는 자료형이다.
struct EFFECT_RECONSTRUCTED_RENDER_TEXTURE_RESOURCE final
{
	uint32_t iOrder = 0u;
	uint64_t iByteCount = 0u;
	string strResourceAuthorityId;
	string strRuntimeAssetId;
	string strRawSha256;
	string strRowSha256;
	EFFECT_RECONSTRUCTED_DDS_SRV_IDENTITY ExpectedSrv;
};

// Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument 내부 람다에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_RENDER_TEXTURE_BINDING final
{
	uint32_t iOrder = 0u;
	uint64_t iActualDdsByteCount = 0u;
	string strBindingAuthorityId;
	string strCandidateBindingId;
	string strCandidateBindingRowSha256;
	string strRecipeId;
	string strMaterialInputFieldId;
	string strSamplerPolicyRowId;
	string strSamplerPolicyRowSha256;
	vector<string> MaterialOccurrenceIds;
	string strRuntimeAssetId;
	string strResourceAuthorityId;
	string strResourceAuthorityRowSha256;
	D3D11_SAMPLER_DESC SamplerDescriptor{};
	string strSamplerSrvColorSpace;
	EFFECT_RECONSTRUCTED_DDS_SRV_IDENTITY ActualDdsSrv;
	string strActualDdsRawSha256;
	string strRowSha256;
};

// EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY가 NeutralProvidersById의 키와 값 사이 대응을 보관할 때 사용하는 자료형이다.
struct EFFECT_RECONSTRUCTED_RENDER_NEUTRAL_PROVIDER final
{
	uint32_t iOrder = 0u;
	string strNeutralProviderId;
	array<float, 4u> RgbaF32{};
	string strEvaluatorSemantic;
	float fSecondaryMultiplyFactor = 0.f;
	float fSignedDistortionOffset = 0.f;
	string strRowSha256;
};

// Effect_ReconstructedExecution.cpp의 Validate_TextureLane의 매개변수 형식으로 쓰인다.
struct EFFECT_RECONSTRUCTED_RENDER_TEXTURE_PROVIDER final
{
	string strProviderKind;
	string strNeutralProviderId;
	string strMaterialInputFieldId;
	string strMaterialInputRowSha256;
	string strTextureBindingId;
	string strTextureBindingRowSha256;
	string strSamplerPolicyRowId;
	string strSamplerPolicyRowSha256;
	string strRuntimeAssetId;
	string strSelectionBasis;
};

// Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument 내부 람다에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_RENDER_RECIPE_TEXTURE_BINDING final
{
	uint32_t iOrder = 0u;
	uint32_t iFeatureMask = 0u;
	bool_t bSecondTextureOperationEnabled = false;
	bool_t bDistortionOperationEnabled = false;
	float fDistortionStrength = 0.f;
	string strRecipeTextureDecisionId;
	string strRecipeId;
	string strRecipeRowSha256;
	string strFamilyId;
	string strFamilyRowSha256;
	EFFECT_RECONSTRUCTED_RENDER_TEXTURE_PROVIDER Texture0Provider;
	EFFECT_RECONSTRUCTED_RENDER_TEXTURE_PROVIDER Texture1Provider;
	string strRowSha256;
};

// EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY가 RendererSlotBindingsById의 키와 값 사이 대응을 보관할 때 사용하는 자료형이다.
struct EFFECT_RECONSTRUCTED_RENDERER_SLOT_BINDING final
{
	uint32_t iOrder = 0u;
	uint32_t iCandidateCount = 0u;
	string strRendererBindingDecisionId;
	string strTextureResourceId;
	string strRendererResourceRowSha256;
	string strMaterialOccurrenceId;
	string strMaterialOccurrenceRowSha256;
	string strRecipeId;
	string strSlotId;
	string strRuntimeAssetId;
	string strSelectedMaterialInputFieldId;
	string strSelectedMaterialInputRowSha256;
	string strSelectedNormalizedParameterName;
	string strSelectedTextureBindingId;
	string strSelectedTextureBindingRowSha256;
	string strSelectedSamplerPolicyRowId;
	string strSelectedSamplerPolicyRowSha256;
	string strDecisionBasis;
	string strRowSha256;
};

enum class EFFECT_RECONSTRUCTED_RENDER_STATE_KIND : uint8_t
{
	BLEND,
	RASTERIZER,
	DEPTH_STENCIL,
	END
};

// Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_ReconstructedDiagnostic 내부 람다에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_RENDER_STATE_DESCRIPTOR final
{
	uint32_t iOrder = 0u;
	EFFECT_RECONSTRUCTED_RENDER_STATE_KIND eKind = EFFECT_RECONSTRUCTED_RENDER_STATE_KIND::END;
	string strRenderStateDecisionId;
	string strRenderBindingId;
	string strRenderBindingRowSha256;
	string strRecipeId;
	string strRecipeRowSha256;
	string strFieldName;
	string strImplementationStateName;
	string strRowSha256;
	D3D11_BLEND_DESC BlendDescriptor{};
	D3D11_RASTERIZER_DESC RasterizerDescriptor{};
	D3D11_DEPTH_STENCIL_DESC DepthStencilDescriptor{};
};

// EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY가 Identity 멤버로 함께 보관하는 상태다. iFormatVersion, iProgramVersion 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY_IDENTITY final
{
	uint32_t iFormatVersion = 0u;
	uint32_t iProgramVersion = 0u;
	uint64_t iSidecarByteCount = 0u;
	string strSchema;
	string strAuthorityId;
	string strProgramId;
	string strProgramSha256;
	string strSidecarDecisionProjectionSha256;
	string strSidecarReceiptSha256;
	string strSidecarRawSha256;
	string strAuthorityLinkSha256;
	string strPublishReceiptSha256;
};

// Effect_ReconstructedExecution.cpp의 Validate_TextureLane의 매개변수 형식으로 쓰인다.
struct EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY final
{
	EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY_IDENTITY Identity;
	map<string, EFFECT_RECONSTRUCTED_RENDER_TEXTURE_RESOURCE, std::less<>> TextureResourcesById;
	map<string, EFFECT_RECONSTRUCTED_RENDER_TEXTURE_BINDING, std::less<>> TextureBindingsById;
	map<string, EFFECT_RECONSTRUCTED_RENDER_NEUTRAL_PROVIDER, std::less<>> NeutralProvidersById;
	map<string, EFFECT_RECONSTRUCTED_RENDER_RECIPE_TEXTURE_BINDING, std::less<>> RecipeTextureBindingsById;
	map<string, EFFECT_RECONSTRUCTED_RENDERER_SLOT_BINDING, std::less<>> RendererSlotBindingsById;
	map<string, EFFECT_RECONSTRUCTED_RENDER_STATE_DESCRIPTOR, std::less<>> RenderStateDescriptorsById;
};

class CEffectCatalog;

class EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY final
{
public:
	// 소유 객체의 m_Identity에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectCatalog::Prepare_ReconstructedRuntimeProgram(Loading_EffectCatalog.cpp)
	const EFFECT_RUNTIME_PROGRAM_CATALOG_IDENTITY& Get_Identity() const
	{
		return m_Identity;
	}
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_ArtistFCoreAuthoring
	// m_pProgram의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_Program() const
	{
		return m_pProgram;
	}
	// 대표 호출 위치 · Effect_ReconstructedExecution.cpp의 CEffectReconstructedSelectedEvaluator::Prepare
	// m_pRenderResourceAuthority의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY> Get_RenderResourceAuthority() const
	{
		return m_pRenderResourceAuthority;
	}
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	// m_pOccurrenceTuning의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_OCCURRENCE_TUNING_DOCUMENT> Get_OccurrenceTuning() const
	{
		return m_pOccurrenceTuning;
	}

private:
	friend class CEffectCatalog;
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY& operator=(const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY&) = delete;

private:
	EFFECT_RUNTIME_PROGRAM_CATALOG_IDENTITY m_Identity;
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> m_pProgram;
	shared_ptr<const EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY> m_pRenderResourceAuthority;
	shared_ptr<const EFFECT_OCCURRENCE_TUNING_DOCUMENT> m_pOccurrenceTuning;

private:
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY(const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY&) = delete;
	// 복원 런타임 프로그램 ID와 읽기 전용 프로그램·렌더 자원 권한 정보를 한 카탈로그 항목에 결합한다.
	EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY(
		EFFECT_RUNTIME_PROGRAM_CATALOG_IDENTITY Identity,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram,
		shared_ptr<const EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY> pRenderResourceAuthority,
		shared_ptr<const EFFECT_OCCURRENCE_TUNING_DOCUMENT> pOccurrenceTuning)
		: m_Identity(std::move(Identity)), m_pProgram(std::move(pProgram)),
		  m_pRenderResourceAuthority(std::move(pRenderResourceAuthority)),
		  m_pOccurrenceTuning(std::move(pOccurrenceTuning))
	{
	}
};

// Loading_EffectCatalog.cpp의 CEffectCatalog::Prepare_ReconstructedRuntimeProgram에서 지역 선언에 쓰고, Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_ANCHOR_BINDING final
{
	string strOwnerEmitterId;
	EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST Request;
};

class EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION final
{
public:
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectReconstructedRuntimeBoundary::Stage
	// m_pCatalogEntry의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Get_CatalogEntry() const
	{
		return m_pCatalogEntry;
	}
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectReconstructedRuntimeBoundary::Stage
	// m_pCatalogEntry가 null인 경우 nullptr를 반환한다. 그 밖에는 m_pCatalogEntry->Get_Program()를 반환한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_Program() const
	{
		return nullptr == m_pCatalogEntry ? nullptr : m_pCatalogEntry->Get_Program();
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	// m_pCatalogEntry가 null인 경우 nullptr를 반환한다. 그 밖에는 m_pCatalogEntry->Get_RenderResourceAuthority()를 반환한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY> Get_RenderResourceAuthority() const
	{
		return nullptr == m_pCatalogEntry ? nullptr : m_pCatalogEntry->Get_RenderResourceAuthority();
	}
	// 소유 객체의 m_AnchorRequests에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectReconstructedRuntimeBoundary::Stage(Loading_EffectCatalog.cpp)
	const vector<EFFECT_RECONSTRUCTED_ANCHOR_BINDING>& Get_AnchorRequests() const
	{
		return m_AnchorRequests;
	}

private:
	friend class CEffectCatalog;
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION& operator=(const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION&) = delete;

private:
	shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> m_pCatalogEntry;
	vector<EFFECT_RECONSTRUCTED_ANCHOR_BINDING> m_AnchorRequests;

private:
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION(const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION&) = delete;
	// 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Prepare_ReconstructedRuntimeProgram
	// 생성 시 m_pCatalogEntry를 초기화해 인스턴스가 이어 사용할 상태를 준비한다. 초기화 입력은 std::move이다.
	EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION(
		shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> pCatalogEntry,
		vector<EFFECT_RECONSTRUCTED_ANCHOR_BINDING> AnchorRequests)
		: m_pCatalogEntry(std::move(pCatalogEntry)), m_AnchorRequests(std::move(AnchorRequests))
	{
	}
};

enum class EFFECT_RECONSTRUCTED_RUNTIME_SEAM : uint8_t
{
	OBJECT,
	PLAYBACK,
	RENDERER,
	END
};

class CEffectReconstructedRuntimeBoundary final
{
public:
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Prepare_ReconstructedArtist31470
	// CEffectCatalog::Prepare_ReconstructedRuntimeProgram에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Prepare_Presentation(
		const string& strEffectAssetId,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
		string& strOutError);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn
	static bool_t Admit_ProductSpawn(const string& strEffectAssetId, string& strOutError);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	bool_t Stage(
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		EFFECT_RECONSTRUCTED_RUNTIME_SEAM eSeam,
		string& strOutError);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Update
	bool_t Admit_Execution(string& strOutError) const;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation
	bool_t Admit_Submit(string& strOutError) const;
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Render
	bool_t Admit_Render(string& strOutError) const;
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_Document
	// m_pPreparation이 보유한 객체 참조를 해제한다.
	void Clear()
	{
		m_pPreparation.reset();
	}
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectReconstructedRuntimeBoundary::Admit_Submit
	// nullptr 값이 m_pPreparation와 다른지 확인한다.
	bool_t Is_Staged() const
	{
		return nullptr != m_pPreparation;
	}
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Collect_TransformHistorySample (반환값을 Preparation에 저장)
	// m_pPreparation의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> Get_Preparation() const
	{
		return m_pPreparation;
	}
	// 대표 호출 위치 · Effect_Object.h의 CEffectObject::Get_ReconstructedRuntimeEntry
	// m_pPreparation가 null인 경우 nullptr를 반환한다. 그 밖에는 m_pPreparation->Get_CatalogEntry()를 반환한다.
	shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Get_CatalogEntry() const
	{
		return nullptr == m_pPreparation ? nullptr : m_pPreparation->Get_CatalogEntry();
	}
	// 대표 호출 위치 · Effect_Object.h의 CEffectObject::Get_ReconstructedRuntimeProgram
	// m_pPreparation가 null인 경우 nullptr를 반환한다. 그 밖에는 m_pPreparation->Get_Program()를 반환한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_Program() const
	{
		return nullptr == m_pPreparation ? nullptr : m_pPreparation->Get_Program();
	}
	// 준비 객체가 있을 때만 그 객체가 보유한 렌더 자원 권한 정보를 전달한다. 아직 준비되지 않았으면 nullptr다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY> Get_RenderResourceAuthority() const
	{
		return nullptr == m_pPreparation ? nullptr : m_pPreparation->Get_RenderResourceAuthority();
	}

private:
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> m_pPreparation;
};

/* Debug authoring hot reload is a two-resource transaction: the catalog
   document identity and its optional visual-program projection must move
   together.  Staging is read-only.  Presentation may prepare the returned
   immutable candidate, commit these pointers, and restore the exact previous
   pointers if its own same-revision renderer replacement fails. */
class EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT final
{
public:
	// 소유 객체의 m_strEffectAssetId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectPresentationService::Reload_SelectedProductEffect(Effect_Presentation.cpp)
	const string& Get_EffectAssetId() const
	{
		return m_strEffectAssetId;
	}
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Reload_SelectedProductEffect
	// 이 객체에 저장된 m_iRuntimeRevision 값을 반환한다.
	uint64_t Get_RuntimeRevision() const
	{
		return m_iRuntimeRevision;
	}
	// 소유 객체의 m_pDocument에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectPresentationService::Reload_SelectedProductEffect(Effect_Presentation.cpp)
	const shared_ptr<const EFFECT_DOCUMENT_DESC>& Get_DocumentShared() const
	{
		return m_pDocument;
	}
	// 소유 객체의 m_pVisualProjection에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectPresentationService::Reload_SelectedProductEffect(Effect_Presentation.cpp)
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Get_VisualProjection() const
	{
		return m_pVisualProjection;
	}

private:
	friend class CEffectCatalog;

private:
	string m_strEffectAssetId;
	uint64_t m_iRuntimeRevision = 0u;
	uint32_t m_iStagingThreadId = 0u;
	std::filesystem::path m_ExpectedAuthoredSourcePath;
	bool_t m_bHadPreviousDocument = false;
	bool_t m_bHadPreviousVisualProjection = false;
	shared_ptr<const EFFECT_DOCUMENT_DESC> m_pPreviousDocument;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> m_pPreviousVisualProjection;
	shared_ptr<const EFFECT_DOCUMENT_DESC> m_pDocument;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> m_pVisualProjection;
	string m_strPreviousCatalogStatus;

private:
	// 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Stage_DebugDirectAuthoredReplacement
	// EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT() = default;
};

/* Debug authoring registration is the insertion counterpart to replacement.
   Stage reloads the canonical EffectCatalog source through the ordinary
   catalog parser and proves that it differs by exactly one direct-authored
   row. Commit inserts that immutable source/document at the current runtime
   revision. Restore is valid only while those exact inserted pointers remain
   current, which lets a failed current-session GPU prewarm roll back without
   disturbing unrelated Product Effects. */
class EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION final
{
public:
	// 소유 객체의 m_strEffectAssetId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool::Try_RegisterSavedEffectForPattern(Effect_Tool_Valtan.cpp)
	const string& Get_EffectAssetId() const
	{
		return m_strEffectAssetId;
	}
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_RegisterSavedEffectForPattern
	// 이 객체에 저장된 m_iRuntimeRevision 값을 반환한다.
	uint64_t Get_RuntimeRevision() const
	{
		return m_iRuntimeRevision;
	}
	// 소유 객체의 m_pDocument에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool::Try_RegisterSavedEffectForPattern(Effect_Tool_Valtan.cpp)
	const shared_ptr<const EFFECT_DOCUMENT_DESC>& Get_DocumentShared() const
	{
		return m_pDocument;
	}
	// 소유 객체의 m_pVisualProjection에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool::Try_RegisterSavedEffectForPattern(Effect_Tool_Valtan.cpp)
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Get_VisualProjection() const
	{
		return m_pVisualProjection;
	}

private:
	friend class CEffectCatalog;

private:
	string m_strEffectAssetId;
	uint64_t m_iRuntimeRevision = 0u;
	uint32_t m_iStagingThreadId = 0u;
	std::filesystem::path m_ExpectedAuthoredSourcePath;
	string m_strExpectedSourceCatalogRawBytes;
	shared_ptr<const EFFECT_DOCUMENT_DESC> m_pDocument;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> m_pVisualProjection;
	string m_strPreviousCatalogStatus;

private:
	// 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Stage_DebugDirectAuthoredRegistration
	// EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION() = default;
};

class CEffectCatalog final
{
public:
	// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs
	static bool_t Load(string& strOutStatus);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Begin_LoadingProductCuePreparation
	static bool_t Capture_ProductLoadStageRequest(
		const string& strEffectAssetId, EFFECT_PRODUCT_LOAD_STAGE_REQUEST& OutRequest, string& strOutStatus);
	// 호출 위치 · Loading_Effect.cpp의 CLoading_Effect::Prepare_Target
	static bool_t Stage_ProductLoadTarget(
		const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request,
		shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& OutResult,
		string& strOutStatus);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Advance_LoadingProductCuePreparation (pResult에 Staged->pCatalogStage 전달)
	// CommitReceipt의 값을 출력 참조 OutCommitReceipt로 옮긴다.
	static bool_t Commit_ProductLoadStage(
		const shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& pResult,
		EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT& OutCommitReceipt,
		shared_ptr<const EFFECT_DOCUMENT_DESC>& OutDocument,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& OutVisualProjection,
		string& strOutStatus);
	/* Standalone catalog consumers may finalize the catalog commit directly.
	   Composite Product-loading callers must use the receipt overload above. */
	static bool_t Commit_ProductLoadStage(
		const shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& pResult,
		shared_ptr<const EFFECT_DOCUMENT_DESC>& OutDocument,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& OutVisualProjection,
		string& strOutStatus);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Advance_LoadingProductCuePreparation
	static bool_t Rollback_ProductLoadStage(EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&& CommitReceipt, string& strOutStatus);
	/* Debug/main-thread only. Stage performs parse/identity/path/projection
	   validation without mutating the loaded catalog. Commit keeps the global
	   runtime revision unchanged so unrelated prepared targets remain valid.
	   Active occurrences retain their old shared document; only later lookups
	   observe the replacement. */
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Reload_SelectedProductEffect
	static bool_t Stage_DebugDirectAuthoredReplacement(
		const string& strEffectAssetId,
		const std::filesystem::path& AuthoredPath,
		shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT>& OutCandidate,
		string& strOutStatus);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Reload_SelectedProductEffect
	static bool_t Commit_DebugDirectAuthoredReplacement(
		const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT>& pCandidate, string& strOutStatus);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Reload_SelectedProductEffect (반환값을 bRestored에 저장)
	static bool_t Restore_DebugDirectAuthoredReplacement(
		const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT>& pCandidate, string& strOutStatus);
	/* Debug/main-thread only. The source Effect and catalog row must already
	   exist on disk. Stage proves the ordinary source catalog is the currently
	   loaded catalog plus exactly this one row; it does not mutate runtime state. */
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_RegisterStaticAreaWorldEffectDraft (strEffectAssetId에 Presentation.effectAssetId 전달)
	static bool_t Stage_DebugDirectAuthoredRegistration(
		const string& strEffectAssetId,
		const std::filesystem::path& AuthoredPath,
		shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& OutCandidate,
		string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_RegisterSavedEffectForPattern
	static bool_t Commit_DebugDirectAuthoredRegistration(
		const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& pCandidate, string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_RegisterSavedEffectForPattern 내부 람다
	static bool_t Restore_DebugDirectAuthoredRegistration(
		const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& pCandidate, string& strOutStatus);
	static shared_ptr<const EFFECT_DOCUMENT_DESC> Find(const string& strEffectAssetId);
	/* Cache-only lookup used by Product spawn. It never performs source-file
	   I/O or mutates catalog status; startup/first lookup and Save activation
	   populate the cache from Data/Effects/Authored. */
	static shared_ptr<const EFFECT_DOCUMENT_DESC> Find_Loaded(const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles
	static shared_ptr<const EFFECT_ASSEMBLY_DESC> Find_Assembly(const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots (strComponentAssetId에 m_EffectDetail.strSelectedComponentId 전달)
	static shared_ptr<const EFFECT_COMPONENT_DESC> Find_Component(const string& strComponentAssetId);
	static shared_ptr<const EFFECT_COMPILED_RUNTIME_DOCUMENT> Find_RuntimeAuthority(const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_ArtistFCoreAuthoring (반환값을 pEntry에 저장)
	static shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Find_RuntimeProgramEntry(
		const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SaveRuntimeOccurrenceTuning (반환값을 pProgram에 저장)
	static shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Find_ReconstructedRuntimeProgram(
		const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Ensure_ArtistFSourceSnapshotForAuthoring (반환값을 pCorpus에 저장)
	static shared_ptr<const EFFECT_VISUAL_PROGRAM_CORPUS> Find_VisualProgramCorpus();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectProductCue (반환값을 Program에 저장)
	static shared_ptr<const EFFECT_VISUAL_PROGRAM> Find_VisualProgram(const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview (반환값을 pCatalogProjection에 저장)
	static shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> Find_VisualProjection(
		const string& strEffectAssetId);
	/* Cache-only projection lookup used by runtime presentation paths that
	   must not trigger document I/O. */
	// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_VisualProgramAuthoring
	static shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> Find_VisualProjection_Loaded(
		const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Presentation.cpp의 Prepare_ProductScreenOverlayTemplate
	static shared_ptr<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING> Find_ScreenOverlayProductBinding(
		const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Ensure_ArtistFSourceSnapshotForAuthoring
	static bool_t Prepare_ReconstructedRuntimeProgram(
		const string& strEffectAssetId,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
		string& strOutError);
	static bool_t Contains(const string& strEffectAssetId);
	/* Destructive authoring preflight only. Re-parses the canonical source
	   catalog without mutating the loaded runtime catalog and fails closed when
	   any source row/path is invalid. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Insert_ValtanStageCopyAfter
	static bool_t Try_ContainsSourceRegistrationFresh(
		const string& strEffectAssetId, bool_t& bOutContains, string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanAreaStaticEffectSection (strEffectAssetId에 row->effectAssetId 전달)
	static bool_t Is_DirectAuthoredDocument(const string& strEffectAssetId);
	// 등록 문서는 카탈로그의 실제 위치를, 새 초안은 ID에 해당하는 기본 저장 위치를 반환한다.
	static std::filesystem::path Get_DirectAuthoredPath(const string& assetId);
	// 폴더 스캔 시 등록 파일명을 문서 ID로 되돌린다. 미등록 파일은 이름을 그대로 사용한다.
	static string Get_AssetIdForAuthoredStem(string stem);
	static bool_t Contains_RuntimeAuthority(const string& strEffectAssetId);
	static bool_t Contains_ReconstructedRuntimeProgram(const string& strEffectAssetId);
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Find
	static bool_t Is_ReconstructedRuntimeProgramAssetId(const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles
	static vector<string> Get_EffectAssetIds();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles
	static vector<string> Get_ComponentAssetIds();
	static vector<string> Get_RuntimeAuthorityAssetIds();
	static vector<string> Get_ReconstructedRuntimeProgramAssetIds();
	static vector<string> Get_VisualProgramAssetIds();
	/* Captures the immutable material-program generation together with the
	   catalog revision it was staged from.  Callers must retain this handle
	   through prewarm instead of resolving the current catalog again. */
	// 대표 호출 위치 · Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Prepare_Catalog (반환값을 Registry에 저장)
	static shared_ptr<const CEffectMaterialProgramRegistry> Acquire_MaterialProgramRegistry();
	// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Initialize
	static uint64_t Get_RuntimeRevision();
	static const string& Get_Status();
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	static void Clear();
};

NS_END
