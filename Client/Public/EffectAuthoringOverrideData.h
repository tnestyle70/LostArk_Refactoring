#pragma once

#include "EffectResourceData.h"
#include "Client_StdDefines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

/* Each override records the compiler value it replaced so the tool can offer
   an exact "Reset to compiler value" without a re-materialize round trip. The
   baseline is refreshed on every re-import, so a reset always lands on the
   current compiler answer rather than a stale one. */
// Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Reset_AllAuthoringOverrides에서 참조하는 자료형이다.
struct EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC final
{
	/* slotId must already exist on the compiler-produced element. */
	string strSlotId;
	string strAssetId;
	string strCompilerAssetId;
};

// Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Reset_AllAuthoringOverrides에서 참조하는 자료형이다.
struct EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC final
{
	/* Name must already be declared by the element's source profile. */
	string strName;
	f32_t fValue = 0.f;
	f32_t fCompilerValue = 0.f;
};

// Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Reset_AllAuthoringOverrides에서 참조하는 자료형이다.
struct EFFECT_AUTHORING_COLOR_OVERRIDE_DESC final
{
	string strName;
	float4_t vValue{};
	float4_t vCompilerValue{};
};

// EFFECT_ELEMENT_DESC가 AuthoringOverrides 멤버로 함께 보관하는 상태다. ResourceBindings, Scalars 값은 이 멤버에 속한다.
struct EFFECT_AUTHORING_OVERRIDES_DESC final
{
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	// ResourceBindings가 비어 있는 경우 그리고 Scalars가 비어 있는 경우 그리고 Colors가 비어 있는 경우 true를 반환한다.
	bool_t Is_Empty() const
	{
		return ResourceBindings.empty() && Scalars.empty() && Colors.empty();
	}
	vector<EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC> ResourceBindings;
	vector<EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC> Scalars;
	vector<EFFECT_AUTHORING_COLOR_OVERRIDE_DESC> Colors;
};

/* Fidelity is a display contract only. It never decides admission: an
   ARTIST_TUNED row can still be APPROXIMATE and refused for product. */
enum class EFFECT_AUTHORING_FIDELITY : uint8_t
{
	EXACT,
	RECONSTRUCTED,
	APPROXIMATE,
	PROJECT_TUNED_APPROX,
	INCOMPLETE,
	END
};

enum class EFFECT_AUTHORED_RUNTIME_CARRIER_KIND : uint8_t
{
	CASCADE_RIBBON_V1,
	ANIMATION_TRAIL_BAKED_EDGE_V1,
	LIGHT_BAKED_EDGE_ATTACHMENT_V1,
	CASCADE_BEAM_V1,
	END
};

enum class EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION : uint8_t
{
	BOUNDED,
	END
};

enum class EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE : uint8_t
{
	FIRST_EDGE,
	END
};

enum class EFFECT_AUTHORED_RUNTIME_COORDINATE_BASIS : uint8_t
{
	UE3_CM_X_Z_NEG_Y_TO_RUNTIME_METERS,
	END
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedRuntimeHistory에서 참조하는 자료형이다.
struct EFFECT_AUTHORED_RUNTIME_EDGE_SAMPLE_DESC final
{
	f32_t fRelativeTimeSeconds = 0.f;
	float3_t vFirstEdgeUE3Cm{};
	float3_t vControlPointUE3Cm{};
	float3_t vSecondEdgeUE3Cm{};
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedRuntimeHistory의 매개변수 형식으로 쓰인다.
struct EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC final
{
	string strHistoryId;
	EFFECT_AUTHORED_RUNTIME_COORDINATE_BASIS eCoordinateBasis = EFFECT_AUTHORED_RUNTIME_COORDINATE_BASIS::END;
	f32_t fSourceEndTimeSeconds = 0.f;
	f32_t fPlaybackClampSeconds = 0.f;
	vector<EFFECT_AUTHORED_RUNTIME_EDGE_SAMPLE_DESC> Samples;
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedCascadeRibbon에서 지역 선언에 쓰는 형식이다.
struct EFFECT_AUTHORED_RUNTIME_CARRIER_DESC final
{
	// 대표 호출 위치 · Effect_ArtistMaterial.h의 Has_ArtistMaterialContract
	// 효과 실행 방식·허용 상태 등 재정의 정보가 모두 기본값인지 검사해 빈 오버라이드를 구분한다.
	bool_t Is_Empty() const
	{
		return eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::END &&
			   eAdmission == EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION::END && strTypeDataModuleStableId.empty() &&
			   strHistoryId.empty() && eEdgeLane == EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE::END;
	}
	uint32_t iFormatVersion = EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION;
	EFFECT_AUTHORED_RUNTIME_CARRIER_KIND eKind = EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::END;
	EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION eAdmission = EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION::END;
	string strTypeDataModuleStableId;
	string strHistoryId;
	EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE eEdgeLane = EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE::END;
};

// EFFECT_DOCUMENT_DESC가 RuntimeExtensions 멤버로 함께 보관하는 상태다. iFormatVersion, BakedEdgeHistories 값은 이 멤버에 속한다.
struct EFFECT_AUTHORED_RUNTIME_EXTENSIONS_DESC final
{
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	// BakedEdgeHistories에 원소가 없으면 true다.
	bool_t Is_Empty() const
	{
		return BakedEdgeHistories.empty();
	}
	uint32_t iFormatVersion = EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION;
	vector<EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC> BakedEdgeHistories;
};

NS_END
