#include "Loading_BossValtanEffectBinding.h"
#include "Shared_Macros.h"
#include "Loading_CommonAnimationJson.h"
#include "ProjectDataRoot.h"
#include "Loading_EffectDocumentCodec.h"

NS_BEGIN(Client)
using namespace AnimationBindingJson;

// 호출 위치 · CValtanPatternEffectBindingDocument::Load
// Is_StableToken(animationAssetId) 검사를 통과하지 못한 경우 빈 값을 반환한다. CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
std::filesystem::path CValtanPatternEffectBindingDocument::Resolve_Path(const string_view animationAssetId)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(animationAssetId))
	{
		return {};
	}

	const string asset{animationAssetId};

	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation/Authored") / std::filesystem::path(asset) /
		std::filesystem::path(asset + ".patterneffects.json"));
}

// 호출 위치 · CValtanPatternEffectBindingDocument::Load
// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "bossArchetypeId", "gameplayAuthority"도 각 필드 형식에 맞춰 읽는다.
bool_t CValtanPatternEffectBindingDocument::Parse_Text(
	const string_view text, BOSS_PATTERN_EFFECT_BINDING_DOCUMENT& outDocument, string& outStatus)
{
	constexpr string_view EFFECT_DOCUMENT_SCHEMA = "lostark.boss-pattern-effects";
	constexpr double EFFECT_DOCUMENT_VERSION = 1.0;
	constexpr size_t MAX_EFFECT_BINDINGS = 512u;

	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) ||
		!Has_ExactProperties(root, {"schema", "formatVersion", "bossArchetypeId", "gameplayAuthority", "bindings"}))
	{
		outStatus = "Boss pattern Effect JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* boss = Required(root, "bossArchetypeId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* gameplayAuthority = Required(root, "gameplayAuthority", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* bindings = Required(root, "bindings", DATA_JSON_TYPE::ARRAY);

	if (nullptr == schema || schema->Get_String() != EFFECT_DOCUMENT_SCHEMA || nullptr == version ||
		version->Get_Number() != EFFECT_DOCUMENT_VERSION || nullptr == boss || !Is_StableToken(boss->Get_String()) ||
		nullptr == gameplayAuthority || nullptr == bindings || bindings->Get_Array().empty() ||
		bindings->Get_Array().size() > MAX_EFFECT_BINDINGS)
	{
		outStatus = "Boss pattern Effect header is invalid.";
		return false;
	}

	BOSS_PATTERN_EFFECT_BINDING_DOCUMENT staged;
	staged.strBossArchetypeId = boss->Get_String();

	// 판단 2. bindings->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : bindings->Get_Array())
	{
		if (!Has_ExactProperties(
				value,
				{"bindingId",
				 "patternId",
				 "semanticStageId",
				 "actionId",
				 "effectAssetId",
				 "effectDocument",
				 "animationBindingDocument",
				 "sourceCatalogDocument",
				 "sourceParticleResourceCatalogDocument",
				 "sourceEvidence",
				 "sourceBranch",
				 "modelBoneEvidence",
				 "sourceOccurrences",
				 "failClosedOccurrences",
				 "productAdmission"}))
		{
			outStatus = "Boss pattern Effect row has an unexpected field set.";
			return false;
		}

		const DATA_JSON_VALUE* bindingId = Required(value, "bindingId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* patternId = Required(value, "patternId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* semanticStageId = Required(value, "semanticStageId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* actionId = Required(value, "actionId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* effectAssetId = Required(value, "effectAssetId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* effectDocument = Required(value, "effectDocument", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* sourceParticleResourceCatalogDocument =
			Required(value, "sourceParticleResourceCatalogDocument", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* sourceEvidence = Required(value, "sourceEvidence", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* sourceBranch = Required(value, "sourceBranch", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* boneEvidence = Required(value, "modelBoneEvidence", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* productAdmission = Required(value, "productAdmission", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* runtimeClip =
			nullptr == sourceBranch ? nullptr : Required(*sourceBranch, "runtimeClipName", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* runtimeBone =
			nullptr == boneEvidence ? nullptr : Required(*boneEvidence, "runtimeBoneName", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* boneAdmission =
			nullptr == boneEvidence ? nullptr : Required(*boneEvidence, "admission", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* admissionStatus =
			nullptr == productAdmission ? nullptr : Required(*productAdmission, "status", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* catalogMapped =
			nullptr == productAdmission ? nullptr
										: Required(*productAdmission, "productCatalogMapped", DATA_JSON_TYPE::BOOLEAN);
		const DATA_JSON_VALUE* animationMapped =
			nullptr == productAdmission ? nullptr
										: Required(*productAdmission, "animationEventMapped", DATA_JSON_TYPE::BOOLEAN);

		// 판단 2-1. 보스 이펙트 행은 패턴·단계·행동·자산 ID와 원본 근거를 잇는다.
		// 클립·본 사용 허용과 카탈로그/애니메이션 매핑 표식도 읽혀야 전투에서 선택할 수 있다.
		if (nullptr == bindingId || !Is_StableToken(bindingId->Get_String()) || nullptr == patternId ||
			!Is_StableToken(patternId->Get_String()) || nullptr == semanticStageId ||
			!Is_StableToken(semanticStageId->Get_String()) || nullptr == actionId ||
			!Is_StableToken(actionId->Get_String()) || nullptr == effectAssetId ||
			!Is_StableToken(effectAssetId->Get_String()) || nullptr == effectDocument ||
			effectDocument->Get_String().empty() || nullptr == sourceParticleResourceCatalogDocument ||
			sourceParticleResourceCatalogDocument->Get_String().empty() || nullptr == sourceEvidence ||
			nullptr == runtimeClip || !Is_StableToken(runtimeClip->Get_String()) || nullptr == runtimeBone ||
			!Is_StableToken(runtimeBone->Get_String()) || nullptr == boneAdmission ||
			boneAdmission->Get_String() != "ADMITTED_EXPLICIT_RUNTIME_BONE" || nullptr == admissionStatus ||
			!Is_StableToken(admissionStatus->Get_String()) || nullptr == catalogMapped || nullptr == animationMapped)
		{
			outStatus = "Boss pattern Effect row is invalid.";
			return false;
		}

		staged.Bindings.push_back(
			{bindingId->Get_String(),
			 patternId->Get_String(),
			 semanticStageId->Get_String(),
			 actionId->Get_String(),
			 effectAssetId->Get_String(),
			 effectDocument->Get_String(),
			 runtimeClip->Get_String(),
			 runtimeBone->Get_String(),
			 admissionStatus->Get_String(),
			 catalogMapped->Get_Boolean(),
			 animationMapped->Get_Boolean()});
	}

	outDocument = std::move(staged);
	outStatus = "Parsed boss pattern Effect bindings.";

	return true;
}

// 호출 위치 · CValtanPatternEffectBindingDocument::Load
// 해당 검증에서 처리를 중단할 때 outStatus에 “Boss pattern Effect owner does not match the target boss.”를 기록하고 해당 요청을 종료한다.
bool_t CValtanPatternEffectBindingDocument::Validate(
	const BOSS_PATTERN_EFFECT_BINDING_DOCUMENT& document,
	const string_view expectedBossArchetypeId,
	const vector<string>& availableClips,
	string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(expectedBossArchetypeId) || document.strBossArchetypeId != expectedBossArchetypeId ||
		document.Bindings.empty() || document.Bindings.size() > 512u)
	{
		outStatus = "Boss pattern Effect owner does not match the target boss.";
		return false;
	}

	unordered_set<string> bindingIds;
	unordered_set<string> actionKeys;
	unordered_set<string> effectAssets;

	for (const BOSS_PATTERN_EFFECT_BINDING& binding : document.Bindings)
	{
		const bool_t bProductAdmitted = binding.strProductAdmissionStatus == "ADMITTED_PRODUCT";
		const std::filesystem::path effectPath{binding.strEffectDocument};

		// 판단 2. bindingIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 2-1. 이펙트 ID와 문서 경로의 안전성·중복, 실제 모델 클립을 확인한다.
		// 제품 승인·카탈로그·애니메이션 이벤트 연결이 모두 확인돼야 바인딩을 받는다.
		if (!Is_StableToken(binding.strBindingId) || !Is_StableToken(binding.strPatternId) ||
			!Is_StableToken(binding.strSemanticStageId) || !Is_StableToken(binding.strActionId) ||
			!Is_StableToken(binding.strEffectAssetId) || !Is_StableToken(binding.strRuntimeClipName) ||
			!Is_StableToken(binding.strRuntimeBoneName) || !Is_StableToken(binding.strProductAdmissionStatus) ||
			effectPath.empty() || effectPath.is_absolute() || binding.strEffectDocument.find("..") != string::npos ||
			!bindingIds.insert(binding.strBindingId).second ||
			!actionKeys.insert(binding.strPatternId + "\n" + binding.strActionId).second ||
			!effectAssets.insert(binding.strEffectAssetId).second ||
			availableClips.end() ==
				std::find(availableClips.begin(), availableClips.end(), binding.strRuntimeClipName) ||
			bProductAdmitted != (binding.bProductCatalogMapped && binding.bAnimationEventMapped))
		{
			outStatus = "Boss pattern Effect binding is duplicate, unsafe, or not admitted.";
			return false;
		}
	}

	outStatus = "Validated " + std::to_string(document.Bindings.size()) + " boss pattern Effect binding(s).";

	return true;
}

// 에셋 ID의 문서를 읽고 임시 바인딩을 검증한 뒤 outDocument로 옮긴다. 열기·검증 실패 시 기존 출력을 보존한다.
bool_t CValtanPatternEffectBindingDocument::Load(
	const string_view animationAssetId,
	const string_view expectedBossArchetypeId,
	const vector<string>& availableClips,
	BOSS_PATTERN_EFFECT_BINDING_DOCUMENT& outDocument,
	string& outStatus)
{
	const std::filesystem::path path = Resolve_Path(animationAssetId);
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		outStatus = "Boss pattern Effect document is missing: " + path.string();
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	BOSS_PATTERN_EFFECT_BINDING_DOCUMENT staged;

	if (!Parse_Text(text, staged, outStatus) || !Validate(staged, expectedBossArchetypeId, availableClips, outStatus))
	{
		return false;
	}

	outDocument = std::move(staged);

	return true;
}

// BOSS_VALTAN 바인딩을 읽어 패턴 트리에 표시할 이펙트 행을 outStage에 준비한다.
bool_t CValtanPatternEffectBindingDocument::Stage_ValtanPatternTree(
	const string_view text,
	const std::filesystem::path& projectDataRoot,
	BOSS_PATTERN_EFFECT_TREE_STAGE& outStage,
	string& outStatus)
{
	constexpr string_view BOSS_ARCHETYPE_ID = "BOSS_VALTAN";

	BOSS_PATTERN_EFFECT_BINDING_DOCUMENT bindingDocument;

	// 판단 1. availableClips.reserve도 bindingDocument를 사용하므로 먼저 Parse_Text의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Parse_Text(text, bindingDocument, outStatus))
	{
		return false;
	}

	vector<string> availableClips;
	availableClips.reserve(bindingDocument.Bindings.size());

	// 판단 2. availableClips에 넣을 값은 bindingDocument.Bindings의 각 항목에서 가져온다.
	for (const BOSS_PATTERN_EFFECT_BINDING& binding : bindingDocument.Bindings)
	{
		availableClips.push_back(binding.strRuntimeClipName);
	}

	std::sort(availableClips.begin(), availableClips.end());
	availableClips.erase(std::unique(availableClips.begin(), availableClips.end()), availableClips.end());

	if (!Validate(bindingDocument, BOSS_ARCHETYPE_ID, availableClips, outStatus))
	{
		return false;
	}

	// 판단 3. projectDataRoot에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (projectDataRoot.empty())
	{
		outStatus = "Valtan Boss Patterns Data root is empty.";
		return false;
	}

	BOSS_PATTERN_EFFECT_TREE_STAGE staged;
	staged.Rows.reserve(bindingDocument.Bindings.size());

	for (const BOSS_PATTERN_EFFECT_BINDING& binding : bindingDocument.Bindings)
	{
		const std::filesystem::path declaredPath{binding.strEffectDocument};
		auto component = declaredPath.begin();

		// 판단 4. declaredPath의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (component == declaredPath.end() || component->generic_string() != "Data")
		{
			outStatus = "Valtan Boss Patterns Effect path is not Data-relative: " + binding.strEffectDocument;
			return false;
		}

		std::filesystem::path relativePath;

		for (++component; component != declaredPath.end(); ++component)
		{
			relativePath /= *component;
		}

		const std::filesystem::path effectPath = (projectDataRoot / relativePath).lexically_normal();
		error_code fileError;

		// 판단 5. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
		if (relativePath.empty() || !std::filesystem::is_regular_file(effectPath, fileError) || fileError)
		{
			outStatus = "Valtan Boss Patterns Effect document is missing: " + effectPath.string();
			return false;
		}

		EFFECT_DOCUMENT_DESC effectDocument;
		string effectError;

		if (!CEffectDocumentCodec::Load(effectPath, effectDocument, effectError))
		{
			outStatus = "Valtan Boss Patterns Effect document is invalid: " + effectError;
			return false;
		}

		if (effectDocument.strEffectAssetId != binding.strEffectAssetId)
		{
			outStatus =
				"Valtan Boss Patterns Effect document ID does not match its binding: " + binding.strEffectAssetId;
			return false;
		}

		BOSS_PATTERN_EFFECT_TREE_ROW row;
		row.strBossArchetypeId = bindingDocument.strBossArchetypeId;
		row.strBindingId = binding.strBindingId;
		row.strPatternId = binding.strPatternId;
		row.strSemanticStageId = binding.strSemanticStageId;
		row.strActionId = binding.strActionId;
		row.strEffectAssetId = binding.strEffectAssetId;
		row.strRuntimeClipName = binding.strRuntimeClipName;
		row.strRuntimeBoneName = binding.strRuntimeBoneName;
		row.strProductAdmissionStatus = binding.strProductAdmissionStatus;
		row.Path = effectPath;
		row.bProductCatalogMapped = binding.bProductCatalogMapped;
		row.bAnimationEventMapped = binding.bAnimationEventMapped;
		staged.Rows.push_back(std::move(row));
	}

	outStage = std::move(staged);
	outStatus = "Staged " + std::to_string(outStage.Rows.size()) + " Valtan Boss Pattern Effect(s).";

	return true;
}
NS_END
