#pragma once

#include "Client_StdDefines.h"

// 발탄 편집 트리 안의 이펙트 cue를 검증하여 추가·수정·삭제하는 공용 편집 인터페이스를 선언한다.

#include "ValtanDataFormat.h"

NS_BEGIN(Client)

enum class VALTAN_EFFECT_CUE_AUTHORING_ADMISSION : uint8_t
{
	DISPLAY_ONLY,
	ADMITTED,
	END
};

// BalanceTool.cpp의 CBalanceTool::Add_ValtanStageEffectCue에서 지역 선언에 쓰는 형식이다.
struct VALTAN_EFFECT_CUE_AUTHORING_CONTEXT final
{
	using SOURCE_MEMBERSHIP_QUERY = function<bool_t(const string&, bool_t&, string&)>;

	VALTAN_EFFECT_CUE_AUTHORING_ADMISSION eAdmission = VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::DISPLAY_ONLY;
	SOURCE_MEMBERSHIP_QUERY QuerySourceMembership;
};

/* Dependency-light mutation boundary shared by CBalanceTool and the Core
   native harness. It owns no disk document and never publishes Product data:
   callers supply one admitted joined tree plus the existing Effect source
   catalog membership query, and commit dirty state only when bOutChanged is
   true. Every rejected operation preserves InOutTree byte-for-value. */
class CValtanPatternEffectCueAuthoring final
{
public:
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Add_ValtanStageEffectCue
	static bool_t Add(
		VALTAN_PATTERN_TREE_VIEW& InOutTree,
		const string& strPatternId,
		const string& strStageId,
		const string& strActionId,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
		const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context,
		bool_t& bOutChanged,
		string& strOutStatus);

	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Update_ValtanStageEffectCue
	static bool_t Update(
		VALTAN_PATTERN_TREE_VIEW& InOutTree,
		const string& strPatternId,
		const string& strStageId,
		const string& strActionId,
		const string& strCueId,
		const string& strOccurrenceId,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
		const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context,
		bool_t& bOutChanged,
		string& strOutStatus);

	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Remove_ValtanStageEffectCue
	static bool_t Remove(
		VALTAN_PATTERN_TREE_VIEW& InOutTree,
		const string& strPatternId,
		const string& strStageId,
		const string& strActionId,
		const string& strCueId,
		const string& strOccurrenceId,
		const string& strEffectAssetId,
		const string& strClipOccurrenceId,
		const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context,
		bool_t& bOutChanged,
		string& strOutStatus);

	// 대표 호출 위치 · ValtanPatternEffectCueAuthoringContractTests.cpp의 VerifyEffectCueAuthoringContract
	static bool_t Validate_Mirrors(const VALTAN_STAGE_VIEW& Stage, string& strOutStatus);
};

NS_END
