#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// 패턴·단계·액션 ID와 재생할 이펙트 문서, 부착할 클립·본을 연결한다.
struct BOSS_PATTERN_EFFECT_BINDING
{
	// BOSS_PATTERN_EFFECT_BINDING의 strBindingId·strPatternId 등 멤버를 선언 순서대로 비교한다.
	// 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_PATTERN_EFFECT_BINDING&) const = default;
	string strBindingId;
	string strPatternId;
	string strSemanticStageId;
	string strActionId;
	string strEffectAssetId;
	string strEffectDocument;
	string strRuntimeClipName;
	string strRuntimeBoneName;
	string strProductAdmissionStatus;

	bool_t bProductCatalogMapped = false;
	bool_t bAnimationEventMapped = false;
};

// Loading_BossValtanEffectBinding.cpp의 CValtanPatternEffectBindingDocument::Load에서 지역 선언에 쓰고, CValtanPatternEffectBindingDocument::Validate에서 매개변수로 받는다.
struct BOSS_PATTERN_EFFECT_BINDING_DOCUMENT
{
	// BOSS_PATTERN_EFFECT_BINDING_DOCUMENT의 strBossArchetypeId·Bindings 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_PATTERN_EFFECT_BINDING_DOCUMENT&) const = default;
	string strBossArchetypeId;
	vector<BOSS_PATTERN_EFFECT_BINDING> Bindings;
};

// Loading_BossValtanEffectBinding.cpp의 CValtanPatternEffectBindingDocument::Stage_ValtanPatternTree에서 지역 선언에 쓰는 형식이다.
struct BOSS_PATTERN_EFFECT_TREE_ROW final
{
	string strBossArchetypeId;
	string strBindingId;
	string strPatternId;
	string strSemanticStageId;
	string strActionId;
	string strEffectAssetId;
	string strRuntimeClipName;
	string strRuntimeBoneName;
	string strProductAdmissionStatus;

	std::filesystem::path Path;

	bool_t bProductCatalogMapped = false;
	bool_t bAnimationEventMapped = false;
};

// Loading_BossValtanEffectBinding.cpp의 CValtanPatternEffectBindingDocument::Stage_ValtanPatternTree에서 지역 선언에 쓰는 형식이다.
struct BOSS_PATTERN_EFFECT_TREE_STAGE final
{
	vector<BOSS_PATTERN_EFFECT_TREE_ROW> Rows;
};

// 보스용 이펙트 문서를 검증한 뒤 패턴 트리가 사용할 경로와 연결 정보를 확정한다.
class CValtanPatternEffectBindingDocument final
{
public:
	static std::filesystem::path Resolve_Path(string_view animationAssetId);

	// 문서 형식과 필수 키를 검사한다. 모든 행을 읽은 뒤 출력 문서를 교체한다.
	static bool_t Parse_Text(string_view text, BOSS_PATTERN_EFFECT_BINDING_DOCUMENT& outDocument, string& outStatus);

	// 대상 보스와 실제 모델의 클립 목록을 대조한다.
	static bool_t Validate(
		const BOSS_PATTERN_EFFECT_BINDING_DOCUMENT& document,
		string_view expectedBossArchetypeId,
		const vector<string>& availableClips,
		string& outStatus);

	// 파일을 읽고 Parse_Text와 Validate를 차례로 통과한 문서만 전달한다.
	static bool_t Load(
		string_view animationAssetId,
		string_view expectedBossArchetypeId,
		const vector<string>& availableClips,
		BOSS_PATTERN_EFFECT_BINDING_DOCUMENT& outDocument,
		string& outStatus);

	// 각 행의 이펙트 파일과 asset ID가 일치해야 전체 목록을 패턴 트리에 넘긴다.
	static bool_t Stage_ValtanPatternTree(
		string_view text,
		const std::filesystem::path& projectDataRoot,
		BOSS_PATTERN_EFFECT_TREE_STAGE& outStage,
		string& outStatus);
};

NS_END
