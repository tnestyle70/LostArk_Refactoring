#include "Loading_CharacterEffectCue.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "Loading_EffectCatalog.h"
#include "ProjectDataRoot.h"
#include <cctype>
#include <charconv>
#include <cstdlib>

// 호출 위치 · Is_ExactAuthoredEffectMapping
// strProductEffectAssetId에 “.authored-baseline”, “.unified” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
static string Unified_AuthoredEffectAssetId(const string_view strProductEffectAssetId)
{
	constexpr string_view LegacyToken = ".authored-baseline";
	constexpr string_view UnifiedSuffix = ".unified";
	string Candidate(strProductEffectAssetId);

	if (const size_t iLegacyToken = Candidate.find(LegacyToken); iLegacyToken != string::npos)
	{
		Candidate.erase(iLegacyToken, LegacyToken.size());
	}

	if (!Candidate.ends_with(UnifiedSuffix))
	{
		Candidate += UnifiedSuffix;
	}

	return Candidate;
}

// 호출 위치 · CAnimationEffectCueDocument::Resolve_PreviewCandidates (strProductEffectAssetId에 Cue.strEffectAssetId 전달)
// 제품 이펙트 ID가 비어 있지 않고 저작 에셋 ID와 직접 일치하거나 통합 저작 ID로 변환했을 때 일치하는지 검사한다.
static bool Is_ExactAuthoredEffectMapping(
	const string_view strProductEffectAssetId, const string_view strAuthoredEffectAssetId)
{
	return !strProductEffectAssetId.empty() &&
		   (strProductEffectAssetId == strAuthoredEffectAssetId ||
			Unified_AuthoredEffectAssetId(strProductEffectAssetId) == strAuthoredEffectAssetId);
}

// 호출 위치 · CAnimationEffectCueDocument::Load_FromText
// 출력 Out의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
static bool Tokenize(const string& Line, vector<string>& Out, string& Error)
{
	Out.clear();
	size_t Cursor = 0u;

	while (Cursor < Line.size())
	{
		while (Cursor < Line.size() && std::isspace(static_cast<unsigned char>(Line[Cursor])))
		{
			++Cursor;
		}

		if (Cursor == Line.size())
		{
			break;
		}

		string Token;
		bool InQuote = false;

		while (Cursor < Line.size())
		{
			const char Character = Line[Cursor++];

			if ('"' == Character)
			{
				InQuote = !InQuote;
				continue;
			}

			// 판단 1. Cursor를 Line의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if ('\\' == Character && InQuote && Cursor < Line.size())
			{
				Token.push_back(Line[Cursor++]);
				continue;
			}

			if (!InQuote && std::isspace(static_cast<unsigned char>(Character)))
			{
				break;
			}

			Token.push_back(Character);
		}

		if (InQuote)
		{
			Error = "Unterminated quote in animevents row.";
			return false;
		}

		Out.push_back(std::move(Token));
	}

	return true;
}

// 호출 위치 · CAnimationEffectCueDocument::Load_FromText (Text에 Start->second 전달)
// 문자열 버퍼를 from_chars로 숫자 변환한다. 변환 오류와 입력 끝까지 소비했는지를 검사한다.
static bool Parse_UInt(const string& Text, uint32_t& Out)
{
	const char* Begin = Text.data();
	const char* End = Begin + Text.size();
	const auto Result = std::from_chars(Begin, End, Out);

	return Result.ec == std::errc{} && Result.ptr == End;
}

// 호출 위치 · Read_Transform 내부 람다 (Text에 Iterator->second 전달)
// Out에 NaN·무한대가 없는지 검사한다.
static bool Parse_Float(const string& Text, float& Out)
{
	char* pEnd = nullptr;
	Out = std::strtof(Text.c_str(), &pEnd);

	return pEnd == Text.c_str() + Text.size() && std::isfinite(Out);
}

// 호출 위치 · CAnimationEffectCueDocument::Load_FromText (반환값을 HitFields에 저장)
// true 값을 인자 bValid에 기록한다.
static map<string, string, std::less<>> Make_Fields(const vector<string>& Tokens, const size_t iFirst, bool& bValid)
{
	map<string, string, std::less<>> Result;
	bValid = true;

	for (size_t iToken = iFirst; iToken < Tokens.size(); ++iToken)
	{
		const size_t Equal = Tokens[iToken].find('=');

		if (string::npos == Equal || 0u == Equal ||
			!Result.emplace(Tokens[iToken].substr(0u, Equal), Tokens[iToken].substr(Equal + 1u)).second)
		{
			bValid = false;
			return {};
		}
	}

	return Result;
}

// 호출 위치 · CAnimationEffectCueDocument::Load_FromText (Out에 Cue.LocalTransform 전달)
// "sz", Out.vScale.z를 Read에 넘긴다.
static bool Read_Transform(const map<string, string, std::less<>>& Fields, Client::EFFECT_TRANSFORM_DESC& Out)
{
	const auto Read = [&Fields](const char* pName, float& Value)
	{
		const auto Iterator = Fields.find(pName);

		return Fields.end() == Iterator || Parse_Float(Iterator->second, Value);
	};

	return Read("px", Out.vPosition.x) && Read("py", Out.vPosition.y) && Read("pz", Out.vPosition.z) &&
		   Read("rx", Out.vRotationDegrees.x) && Read("ry", Out.vRotationDegrees.y) &&
		   Read("rz", Out.vRotationDegrees.z) && Read("sx", Out.vScale.x) && Read("sy", Out.vScale.y) &&
		   Read("sz", Out.vScale.z) && Out.vScale.x > 0.f && Out.vScale.y > 0.f && Out.vScale.z > 0.f;
}

static constexpr f32_t CUE_ROOT_AFFINE_TOLERANCE = 0.00001f;
static constexpr f32_t CUE_ROOT_MINIMUM_BASIS_LENGTH = 0.00000001f;
static constexpr f32_t CUE_ROOT_MINIMUM_NORMALIZED_DETERMINANT = 0.0001f;

// 대표 호출 위치 · Is_ValidCueRootMatrix (X에 Value._11 전달)
// X * X + Y * Y + Z * Z의 제곱근을 계산해 반환한다.
static f32_t CueRoot_BasisLength(const f32_t X, const f32_t Y, const f32_t Z)
{
	return std::sqrt(X * X + Y * Y + Z * Z);
}

// 대표 호출 위치 · Is_ValidCueRootMatrix
// 큐의 루트 행렬에서 상단 3×3의 행렬식을 계산해 좌표축이 퇴화했는지 검사할 때 사용한다.
static f32_t CueRoot_Determinant(const float4x4_t& Value)
{
	return Value._11 * (Value._22 * Value._33 - Value._23 * Value._32) -
		   Value._12 * (Value._21 * Value._33 - Value._23 * Value._31) +
		   Value._13 * (Value._21 * Value._32 - Value._22 * Value._31);
}

// 호출 위치 · CAnimationEffectCueDocument::Try_ComposeRootTransform
// 큐 루트의 모든 성분이 유한하고 정규화한 행렬식이 허용되는지 확인한다.
static bool_t Is_ValidCueRootMatrix(const float4x4_t& Value)
{
	const f32_t* const pValues = &Value._11;

	if (!std::all_of(
			pValues,
			pValues + 16u,
			[](const f32_t fValue)
			{
				return std::isfinite(fValue);
			}) ||
		std::abs(Value._14) > CUE_ROOT_AFFINE_TOLERANCE || std::abs(Value._24) > CUE_ROOT_AFFINE_TOLERANCE ||
		std::abs(Value._34) > CUE_ROOT_AFFINE_TOLERANCE || std::abs(Value._44 - 1.f) > CUE_ROOT_AFFINE_TOLERANCE)
	{
		return false;
	}

	const f32_t fScaleX = CueRoot_BasisLength(Value._11, Value._12, Value._13);
	const f32_t fScaleY = CueRoot_BasisLength(Value._21, Value._22, Value._23);
	const f32_t fScaleZ = CueRoot_BasisLength(Value._31, Value._32, Value._33);

	// 판단 1. fScaleX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fScaleX) || !std::isfinite(fScaleY) || !std::isfinite(fScaleZ) ||
		fScaleX <= CUE_ROOT_MINIMUM_BASIS_LENGTH || fScaleY <= CUE_ROOT_MINIMUM_BASIS_LENGTH ||
		fScaleZ <= CUE_ROOT_MINIMUM_BASIS_LENGTH)
	{
		return false;
	}

	const f32_t fNormalizedDeterminant = std::abs(CueRoot_Determinant(Value)) / (fScaleX * fScaleY * fScaleZ);

	return std::isfinite(fNormalizedDeterminant) && fNormalizedDeterminant >= CUE_ROOT_MINIMUM_NORMALIZED_DETERMINANT;
}

NS_BEGIN(Client)
// 호출 위치 · CAnimationEffectCueDocument::Resolve_PreviewCandidates
// iCueStartMs 값이 Clip.iSourceStartMs 이상인 경우 그리고 0u 값이 Clip.iPlayMs와 같은 경우 또는 iCueStartMs 값이 iSourceEndMs 미만인 경우 true를 반환한다.
bool_t CAnimationEffectCueDocument::Is_CueStartInClipWindow(
	const ANIMATION_SKILL_CLIP& Clip, const uint32_t iCueStartMs)
{
	const uint64_t iSourceEndMs = static_cast<uint64_t>(Clip.iSourceStartMs) + static_cast<uint64_t>(Clip.iPlayMs);

	return iCueStartMs >= Clip.iSourceStartMs && (0u == Clip.iPlayMs || iCueStartMs < iSourceEndMs);
}

// 호출 위치 · Try_ComposeCueScalePolicyRoot(Effect_Presentation.cpp)
// Is_ValidCueRootMatrix(Staged) 검사를 통과하지 못한 경우 false를 반환한다. Staged 값을 인자 OutRoot에 기록한다.
bool_t CAnimationEffectCueDocument::Try_ComposeRootTransform(
	const EFFECT_TRANSFORM_DESC& Local,
	const float4x4_t& SampledRootAnchor,
	const EFFECT_ORIENTATION_POLICY eOrientationPolicy,
	const f32_t fActionFacingYawDegrees,
	float4x4_t& OutRoot)
{
	const bool_t bFiniteLocal = std::isfinite(Local.vPosition.x) && std::isfinite(Local.vPosition.y) &&
								std::isfinite(Local.vPosition.z) && std::isfinite(Local.vRotationDegrees.x) &&
								std::isfinite(Local.vRotationDegrees.y) && std::isfinite(Local.vRotationDegrees.z) &&
								std::isfinite(Local.vScale.x) && std::isfinite(Local.vScale.y) &&
								std::isfinite(Local.vScale.z);

	if (!bFiniteLocal || Local.vScale.x <= 0.f || Local.vScale.y <= 0.f || Local.vScale.z <= 0.f ||
		!Is_ValidCueRootMatrix(SampledRootAnchor) || eOrientationPolicy >= EFFECT_ORIENTATION_POLICY::END)
	{
		return false;
	}

	float4x4_t EffectiveAnchor = SampledRootAnchor;

	// 판단 1. EFFECT_ORIENTATION_POLICY::ACTION_FACING 상태에 들어온 경우의 동작은 CueRoot_BasisLength 호출로 처리한다.
	if (EFFECT_ORIENTATION_POLICY::ACTION_FACING == eOrientationPolicy)
	{
		// 판단 1-1. fActionFacingYawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(fActionFacingYawDegrees))
		{
			return false;
		}

		const f32_t fScaleX = CueRoot_BasisLength(SampledRootAnchor._11, SampledRootAnchor._12, SampledRootAnchor._13);
		const f32_t fScaleY = CueRoot_BasisLength(SampledRootAnchor._21, SampledRootAnchor._22, SampledRootAnchor._23);
		const f32_t fScaleZ = CueRoot_BasisLength(SampledRootAnchor._31, SampledRootAnchor._32, SampledRootAnchor._33);
		const f32_t fSignedNormalizedDeterminant =
			CueRoot_Determinant(SampledRootAnchor) / (fScaleX * fScaleY * fScaleZ);

		if (!std::isfinite(fSignedNormalizedDeterminant) ||
			fSignedNormalizedDeterminant <= CUE_ROOT_MINIMUM_NORMALIZED_DETERMINANT)
		{
			return false;
		}

		DirectX::XMStoreFloat4x4(
			&EffectiveAnchor,
			DirectX::XMMatrixScaling(fScaleX, fScaleY, fScaleZ) *
				DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(fActionFacingYawDegrees)) *
				DirectX::XMMatrixTranslation(SampledRootAnchor._41, SampledRootAnchor._42, SampledRootAnchor._43));
	}

	float4x4_t Staged{};
	DirectX::XMStoreFloat4x4(
		&Staged,
		DirectX::XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
			DirectX::XMMatrixRotationRollPitchYaw(
				DirectX::XMConvertToRadians(Local.vRotationDegrees.x),
				DirectX::XMConvertToRadians(Local.vRotationDegrees.y),
				DirectX::XMConvertToRadians(Local.vRotationDegrees.z)) *
			DirectX::XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z) *
			DirectX::XMLoadFloat4x4(&EffectiveAnchor));

	if (!Is_ValidCueRootMatrix(Staged))
	{
		return false;
	}

	OutRoot = Staged;

	return true;
}

// 호출 위치 · CEffect_Tool::Synchronize_LoadedSkillPreview(Effect_Tool_Playback.cpp)
// 입력 strAuthoredEffectAssetId로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutCandidates로 옮긴다.
bool_t CAnimationEffectCueDocument::Resolve_PreviewCandidates(
	const ANIMATION_SKILL_BINDING& Binding,
	const vector<ANIMATION_EFFECT_CUE>& ProductCues,
	const string_view strAuthoredEffectAssetId,
	vector<ANIMATION_EFFECT_PREVIEW_CANDIDATE>& OutCandidates,
	string& strOutStatus)
{
	if (LostArk::Shared::INVALID_SKILL_ID == Binding.iSkillId || Binding.Stages.empty() ||
		strAuthoredEffectAssetId.empty())
	{
		strOutStatus = "Effect preview candidate resolver received an invalid binding or Effect ID.";
		return false;
	}

	vector<ANIMATION_EFFECT_PREVIEW_CANDIDATE> Staged;
	size_t iBoundClipOrdinal = 0u;

	for (size_t iStage = 0u; iStage < Binding.Stages.size(); ++iStage)
	{
		const ANIMATION_SKILL_STAGE& Stage = Binding.Stages[iStage];

		for (size_t iClip = 0u; iClip < Stage.Clips.size(); ++iClip, ++iBoundClipOrdinal)
		{
			const ANIMATION_SKILL_CLIP& Clip = Stage.Clips[iClip];

			// 판단 1. Staged에 넣을 값은 ProductCues의 각 항목에서 가져온다.
			for (const ANIMATION_EFFECT_CUE& Cue : ProductCues)
			{
				// 판단 1-1. 이번 순회가 찾는 이름은 Clip다. Cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (Cue.strClipName != Clip.strClipName || !Is_CueStartInClipWindow(Clip, Cue.iStartMs) ||
					!Is_ExactAuthoredEffectMapping(Cue.strEffectAssetId, strAuthoredEffectAssetId))
				{
					continue;
				}

				Staged.push_back({iBoundClipOrdinal, iStage, iClip, Clip, Cue});
			}
		}
	}

	// 판단 2. Staged에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Staged.empty())
	{
		strOutStatus = "No Product animevents cue maps Effect '" + string(strAuthoredEffectAssetId) +
					   "' to an ordered skillbinding clip.";
		return false;
	}

	OutCandidates = std::move(Staged);
	strOutStatus = "Resolved " + std::to_string(OutCandidates.size()) + " exact Product cue preview candidate(s).";

	return true;
}

bool_t CAnimationEffectCueDocument::Load_ForProductPrewarm(
	const string& strAnimationAssetId, ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument, string& strOutStatus)
{
	// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strAnimationAssetId.empty())
	{
		strOutStatus = "Animation asset ID is empty.";
		return false;
	}

	const std::filesystem::path Relative = std::filesystem::path(L"Animation") / L"Authored" /
										   std::filesystem::path(strAnimationAssetId) /
										   (std::filesystem::path(strAnimationAssetId).wstring() + L".animevents");
	const std::filesystem::path Path = CProjectDataRoot::Resolve(Relative);
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "Missing animation event document: " + Path.string();
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	ANIMATION_EFFECT_CUE_DOCUMENT Staged;
	vector<string> ReferencedClips;

	if (!Load_FromText(strAnimationAssetId, Text, {}, Staged, strOutStatus, false, &ReferencedClips) ||
		!Load_Projectiles(strAnimationAssetId, ReferencedClips, Staged.Projectiles, strOutStatus, false))
	{
		return false;
	}

	OutDocument = std::move(Staged);
	strOutStatus = "Loaded " + std::to_string(OutDocument.Cues.size()) +
				   " admitted animation Effect cues for Product prewarm without a live model.";

	// 판단 2. OutDocument.UnavailableEffectAssetIds에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!OutDocument.UnavailableEffectAssetIds.empty())
	{
		strOutStatus +=
			" Isolated " + std::to_string(OutDocument.UnavailableEffectAssetIds.size()) +
			" unavailable exact catalog target(s); first: " + OutDocument.UnavailableEffectAssetIds.front() + ".";
	}

	return true;
}

// 호출 위치 · CAnimationEffectCueDocument::Load_ForProductPrewarm
// strAnimationAssetId에서 schema, formatVersion, animationAssetId 등의 값을 Staged에 준비한다. 검증에 성공했을 때 완성한 값을 OutProjectiles로 옮긴다.
bool_t CAnimationEffectCueDocument::Load_Projectiles(
	const string& strAnimationAssetId,
	const vector<string>& AvailableClips,
	vector<ANIMATION_PROJECTILE_CUE>& OutProjectiles,
	string& strOutStatus,
	const bool_t bFilterToAvailableClips)
{
	OutProjectiles.clear();

	const std::filesystem::path Relative =
		std::filesystem::path(L"Animation") / L"Authored" / std::filesystem::path(strAnimationAssetId) /
		(std::filesystem::path(strAnimationAssetId).wstring() + L".projectiles.json");
	const std::filesystem::path Path = CProjectDataRoot::Resolve(Relative);
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		return true;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE Root;
	string Error;

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		strOutStatus = "Animation projectile document is not valid JSON: " + Error;
		return false;
	}

	const DATA_JSON_VALUE* pSchema = Root.Find("schema");
	const DATA_JSON_VALUE* pVersion = Root.Find("formatVersion");
	const DATA_JSON_VALUE* pAsset = Root.Find("animationAssetId");
	const DATA_JSON_VALUE* pRows = Root.Find("projectiles");

	if (nullptr == pSchema || !pSchema->Is_String() || "lostark.animation-projectiles" != pSchema->Get_String() ||
		nullptr == pVersion || !pVersion->Is_Number() || 1.0 != pVersion->Get_Number() || nullptr == pAsset ||
		!pAsset->Is_String() || strAnimationAssetId != pAsset->Get_String() || nullptr == pRows || !pRows->Is_Array())
	{
		strOutStatus = "Animation projectile document header is invalid.";
		return false;
	}

	const unordered_set<string> ClipSet(AvailableClips.begin(), AvailableClips.end());
	const auto Read_Number = [](const DATA_JSON_VALUE& Object, const char* pKey, double& OutValue)
	{
		const DATA_JSON_VALUE* pValue = Object.Find(pKey);

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
		if (nullptr == pValue || !pValue->Is_Number())
		{
			return false;
		}

		OutValue = pValue->Get_Number();
		return std::isfinite(OutValue);
	};
	const auto To_Cm = [](const double Meters)
	{
		return static_cast<int32_t>(std::lround(Meters * 100.0));
	};
	vector<ANIMATION_PROJECTILE_CUE> Staged;

	// 판단 3. pRows->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& Row : pRows->Get_Array())
	{
		const DATA_JSON_VALUE* pClip = Row.Is_Object() ? Row.Find("clip") : nullptr;
		const DATA_JSON_VALUE* pKind = Row.Is_Object() ? Row.Find("kind") : nullptr;
		const DATA_JSON_VALUE* pOrigin = Row.Is_Object() ? Row.Find("origin") : nullptr;
		const DATA_JSON_VALUE* pHits = Row.Is_Object() ? Row.Find("hits") : nullptr;
		double StartMs = 0.0, Speed = 0.0, MinDistance = 0.0, MaxDistance = 0.0;
		double LifeMs = 0.0, Radius = 0.0, OffsetForward = 0.0, OffsetRight = 0.0;

		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pClip의 JSON 형식을 먼저 확인한다.
		// 판단 3-2. 투사체의 클립·종류·기준점과 전방 오프셋·시작 시각, 최소/최대 거리와 반경을 확인한다.
		// 궤적이나 충돌 범위를 정할 수 없는 행은 추가하지 않는다.
		if (nullptr == pClip || !pClip->Is_String() || nullptr == pKind || !pKind->Is_String() || nullptr == pOrigin ||
			!pOrigin->Is_String() || ("CASTER" != pOrigin->Get_String() && "AIM" != pOrigin->Get_String()) ||
			nullptr == pHits || !pHits->Is_Array() || !Read_Number(Row, "offsetForward", OffsetForward) ||
			!Read_Number(Row, "offsetRight", OffsetRight) || !Read_Number(Row, "startMs", StartMs) || StartMs < 0.0 ||
			!Read_Number(Row, "speed", Speed) || Speed < 0.0 || !Read_Number(Row, "minDistance", MinDistance) ||
			MinDistance < 0.0 || !Read_Number(Row, "maxDistance", MaxDistance) || MaxDistance < 0.0 ||
			!Read_Number(Row, "lifeMs", LifeMs) || LifeMs <= 0.0 || !Read_Number(Row, "radius", Radius) || Radius < 0.0)
		{
			strOutStatus = "Animation projectile row is invalid.";
			return false;
		}

		ANIMATION_PROJECTILE_CUE Cue;
		Cue.strClipName = pClip->Get_String();

		const string& Kind = pKind->Get_String();

		if ("MISSILE" == Kind)
		{
			Cue.iKind = 0u;
		}
		else if ("FIXAREA" == Kind)
		{
			Cue.iKind = 1u;
		}
		else if ("GRENADE" == Kind)
		{
			Cue.iKind = 2u;
		}
		else if ("TRACE" == Kind)
		{
			Cue.iKind = 3u;
		}
		else
		{
			strOutStatus = "Animation projectile kind is invalid.";
			return false;
		}

		Cue.iOrigin = "AIM" == pOrigin->Get_String() ? 1u : 0u;
		Cue.fOffsetForward = static_cast<f32_t>(OffsetForward);
		Cue.fOffsetRight = static_cast<f32_t>(OffsetRight);
		Cue.iStartMs = static_cast<uint32_t>(StartMs);
		Cue.fSpeed = static_cast<f32_t>(Speed);
		Cue.fMinDistance = static_cast<f32_t>(MinDistance);
		Cue.fMaxDistance = static_cast<f32_t>(MaxDistance);
		Cue.iLifeMs = static_cast<uint32_t>(LifeMs);
		Cue.fRadius = static_cast<f32_t>(Radius);

		// 판단 3-2. Cue.Shapes에 넣을 값은 pHits->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& Hit : pHits->Get_Array())
		{
			double AreaType = 0.0, Range = 0.0, Angle = 0.0, Width = 0.0;
			double Height = 0.0, Offset = 0.0, Inner = 0.0;

			// 판단 3-2-1. To_Cm도 Range를 사용하므로 먼저 Read_Number의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!Hit.Is_Object() || !Read_Number(Hit, "areaType", AreaType) || AreaType < 1.0 || AreaType > 3.0 ||
				!Read_Number(Hit, "range", Range) || Range <= 0.0 || !Read_Number(Hit, "angle", Angle) || Angle < 0.0 ||
				Angle > 360.0 || !Read_Number(Hit, "width", Width) || Width < 0.0 ||
				!Read_Number(Hit, "height", Height) || Height < 0.0 || !Read_Number(Hit, "offset", Offset) ||
				!Read_Number(Hit, "inner", Inner) || Inner < 0.0)
			{
				strOutStatus = "Animation projectile hit is invalid.";
				return false;
			}

			HIT_AREA_SHAPE Shape{};
			Shape.iAreaType = static_cast<int32_t>(AreaType);
			Shape.iAreaRange = To_Cm(Range);
			/* The wire reads a box width and a fan sweep from the same field,
			   as the official AreaAngle column does. */
			Shape.iAreaAngle = 2 == Shape.iAreaType ? To_Cm(Width) : static_cast<int32_t>(std::lround(Angle));
			Shape.iAreaHeight = To_Cm(Height);
			Shape.iAreaOffsetX = To_Cm(Offset);
			Shape.iAreaInner = To_Cm(Inner);
			Cue.Shapes.push_back(Shape);
		}

		if (bFilterToAvailableClips && !ClipSet.contains(Cue.strClipName))
		{
			continue;
		}

		if (!ClipSet.contains(Cue.strClipName))
		{
			strOutStatus = "Animation projectile row names an unknown clip: " + Cue.strClipName;
			return false;
		}

		Staged.push_back(std::move(Cue));
	}

	OutProjectiles = std::move(Staged);

	return true;
}

bool_t CAnimationEffectCueDocument::Load_WithCatalogSnapshot(
	const string& strAnimationAssetId,
	const vector<string>& AvailableClips,
	ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
	string& strOutStatus,
	const unordered_set<string>& EffectAssetIds)
{
	return Load_Internal(strAnimationAssetId, AvailableClips, OutDocument, strOutStatus, false, &EffectAssetIds);
}

// 호출 위치 · CCharacter::Load_EffectCues(Character.cpp)
// strAnimationAssetId, AvailableClips, OutDocument를 Load_Internal에 전달해 얻은 결과를 반환한다.
bool_t CAnimationEffectCueDocument::Load(
	const string& strAnimationAssetId,
	const vector<string>& AvailableClips,
	ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
	string& strOutStatus,
	const bool_t bFilterToAvailableClips)
{
	return Load_Internal(
		strAnimationAssetId,
		AvailableClips,
		OutDocument,
		strOutStatus,
		bFilterToAvailableClips,
		nullptr);
}

// 사용할 수 있는 클립 목록과 필터 옵션을 넘겨 상세 Load_FromText를 호출한다. 추가 출력 포인터에는 nullptr를 전달한다.
// 직접 호출 위치 · CEffect_Tool::Refresh_AllEffects(Effect_Tool_DocumentIo.cpp), CEffect_Tool::Synchronize_LoadedSkillPreview(Effect_Tool_Playback.cpp).
bool_t CAnimationEffectCueDocument::Load_FromText(
	const string& strAnimationAssetId,
	const string_view Text,
	const vector<string>& AvailableClips,
	ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
	string& strOutStatus,
	const bool_t bFilterToAvailableClips)
{
	return Load_FromText(
		strAnimationAssetId,
		Text,
		AvailableClips,
		OutDocument,
		strOutStatus,
		bFilterToAvailableClips,
		nullptr);
}

// 애니메이션 에셋 ID와 이벤트 문서가 있어야 큐를 해석한다. 사용 가능한 클립에 대한 필터와 확인할 수 없는 이펙트 ID를 결과에 반영한다.
// 직접 호출 위치 · CAnimationEffectCueDocument::Load_Internal(Loading_CharacterEffectCue.cpp).
bool_t CAnimationEffectCueDocument::Load_FromText(
	const string& strAnimationAssetId,
	const string_view Text,
	const vector<string>& AvailableClips,
	ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
	string& strOutStatus,
	const bool_t bFilterToAvailableClips,
	vector<string>* pOutReferencedClips,
	const unordered_set<string>* pEffectAssetIds)
{
	if (strAnimationAssetId.empty() || Text.empty())
	{
		strOutStatus = "Animation asset ID or event text is empty.";
		return false;
	}

	istringstream Input{string(Text)};

	string HeaderLine;

	if (!std::getline(Input, HeaderLine))
	{
		strOutStatus = "Animation event document is empty.";
		return false;
	}

	vector<string> Tokens;
	string Error;

	if (!Tokenize(HeaderLine, Tokens, Error) || Tokens.size() != 4u || "LOSTARK_ANIM_EVENTS" != Tokens[0])
	{
		strOutStatus = Error.empty() ? "Invalid animation event header." : Error;
		return false;
	}

	uint32_t Version = 0u;
	uint32_t DeclaredRows = 0u;

	if (!Parse_UInt(Tokens[1], Version) || Version < 3u || Version > 6u || Tokens[2] != strAnimationAssetId ||
		!Parse_UInt(Tokens[3], DeclaredRows))
	{
		strOutStatus = "Animation event header owner/version/count is invalid.";
		return false;
	}

	const bool_t bDiscoverReferencedClips = nullptr != pOutReferencedClips;

	if (bDiscoverReferencedClips && (!AvailableClips.empty() || bFilterToAvailableClips))
	{
		strOutStatus = "Animation event clip discovery arguments are incompatible.";
		return false;
	}

	const unordered_set<string> ClipSet(AvailableClips.begin(), AvailableClips.end());
	unordered_set<string> ReferencedClipSet;
	const auto Is_AvailableClip = [&ClipSet, &ReferencedClipSet, bDiscoverReferencedClips](const string& ClipName)
	{
		return bDiscoverReferencedClips ? ReferencedClipSet.contains(ClipName) : ClipSet.contains(ClipName);
	};
	unordered_set<string> Keys;
	ANIMATION_EFFECT_CUE_DOCUMENT Staged;
	Staged.iFormatVersion = Version;
	Staged.strAnimationAssetId = strAnimationAssetId;
	uint32_t ActualRows = 0u;
	string Line;

	while (std::getline(Input, Line))
	{
		if (Line.empty())
		{
			continue;
		}

		++ActualRows;

		if (!Tokenize(Line, Tokens, Error) || Tokens.size() < 3u)
		{
			strOutStatus = Error.empty() ? "Invalid animation event row." : Error;
			return false;
		}

		if (bDiscoverReferencedClips && ("EFFECT" == Tokens[1] || "HIT" == Tokens[1]))
		{
			ReferencedClipSet.insert(Tokens[0]);
		}

		if ("HIT" == Tokens[1])
		{
			if (bFilterToAvailableClips && !Is_AvailableClip(Tokens[0]))
			{
				continue;
			}

			bool HitFieldsValid = false;
			const auto HitFields = Make_Fields(Tokens, 2u, HitFieldsValid);

			if (!HitFieldsValid)
			{
				strOutStatus = "Animation HIT row has an invalid or duplicate field.";
				return false;
			}

			ANIMATION_HIT_CUE Hit;
			Hit.strClipName = Tokens[0];

			const auto Read_UInt = [&HitFields](const char* pName, uint32_t& Value)
			{
				const auto Iterator = HitFields.find(pName);

				return HitFields.end() == Iterator || Parse_UInt(Iterator->second, Value);
			};
			const auto Read_Int = [&HitFields](const char* pName, int32_t& Value)
			{
				const auto Iterator = HitFields.find(pName);

				if (HitFields.end() == Iterator)
				{
					return true;
				}

				const char* Begin = Iterator->second.data();
				const char* End = Begin + Iterator->second.size();
				const auto Result = std::from_chars(Begin, End, Value);

				return Result.ec == std::errc{} && Result.ptr == End;
			};
			const auto Start = HitFields.find("startms");

			if (HitFields.end() == Start || !Parse_UInt(Start->second, Hit.iStartMs))
			{
				strOutStatus = "Animation HIT row has an invalid startms.";
				return false;
			}

			Hit.iEndMs = Hit.iStartMs;

			// 판단 1-1. 타격 행의 반복 간격·폐쇄/개방 시간, 반경·내경·형태와 참조 클립을 함께 확인한다.
			// 실제 클립 구간에 유효한 판정 형태를 만들 수 있어야 한다.
			if (!Read_UInt("endms", Hit.iEndMs) || !Read_UInt("rep", Hit.iRepeatCount) ||
				!Read_UInt("repms", Hit.iRepeatMs) || !Read_Int("area", Hit.Shape.iAreaType) ||
				!Read_Int("ar", Hit.Shape.iAreaRange) || !Read_Int("aa", Hit.Shape.iAreaAngle) ||
				!Read_Int("ah", Hit.Shape.iAreaHeight) || !Read_Int("ax", Hit.Shape.iAreaOffsetX) ||
				!Read_Int("arem", Hit.Shape.iAreaInner) || Hit.iEndMs < Hit.iStartMs || Hit.iRepeatCount < 1u ||
				!Is_AvailableClip(Hit.strClipName))
			{
				strOutStatus = "Animation HIT row failed clip/time/shape validation.";
				return false;
			}

			Staged.Hits.push_back(std::move(Hit));
			continue;
		}

		if ("SOUND" == Tokens[1])
		{
			/* SOUND is pure Client presentation (no damage/gameplay authority depends on
            it) and its raw authored data is looser than HIT's: many rows reference clips
            outside this model's AvailableClips (voice/vfx-only variants never wired into
            every model), and many rows are authored with an intentionally empty
            payload="" (a timing marker with no sound assigned yet) or without the trailing
            src=orig field other rows have. None of that is a data error worth failing the
            whole document (and taking EFFECT/HIT cues down with it) over -- skip just the
            one malformed/unresolvable row and keep parsing. */
			if (!Is_AvailableClip(Tokens[0]))
			{
				continue;
			}

			bool SoundFieldsValid = false;
			const auto SoundFields = Make_Fields(Tokens, 2u, SoundFieldsValid);

			if (!SoundFieldsValid)
			{
				continue;
			}

			const auto StartField = SoundFields.find("startms");
			const auto PayloadField = SoundFields.find("payload");
			ANIMATION_SOUND_CUE Sound;

			// 판단 1. SoundFields의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (SoundFields.end() == StartField || !Parse_UInt(StartField->second, Sound.iStartMs) ||
				SoundFields.end() == PayloadField || PayloadField->second.empty())
			{
				continue;
			}

			Sound.strClipName = Tokens[0];

			const string& Payload = PayloadField->second;
			const auto DotPos = Payload.find('.');
			Sound.strEventName = (string::npos == DotPos) ? Payload : Payload.substr(DotPos + 1u);
			Staged.Sounds.push_back(std::move(Sound));
			continue;
		}

		if ("SHAKE" == Tokens[1])
		{
			/* Presentation only, same leniency as SOUND for clips outside this
            model and for legacy rows without a spec. A present spec must parse:
            it is extractor output, so corruption fails the document like HIT. */
			if (!Is_AvailableClip(Tokens[0]))
			{
				continue;
			}

			bool ShakeFieldsValid = false;
			const auto ShakeFields = Make_Fields(Tokens, 2u, ShakeFieldsValid);

			if (!ShakeFieldsValid)
			{
				strOutStatus = "Animation SHAKE row has an invalid or duplicate field.";
				return false;
			}

			const auto PayloadField = ShakeFields.find("payload");

			if (ShakeFields.end() == PayloadField || PayloadField->second.empty())
			{
				continue;
			}

			ANIMATION_CAMERA_SHAKE_CUE Shake;
			Shake.strClipName = Tokens[0];

			const auto StartField = ShakeFields.find("startms");

			if (ShakeFields.end() == StartField || !Parse_UInt(StartField->second, Shake.iStartMs))
			{
				strOutStatus = "Animation SHAKE row has an invalid startms.";
				return false;
			}

			string SpecStatus;

			if (!CCameraShakeService::Parse_PayloadSpec(PayloadField->second, Shake.Spec, SpecStatus))
			{
				strOutStatus = "Animation SHAKE payload is invalid: " + SpecStatus;
				return false;
			}

			Staged.Shakes.push_back(std::move(Shake));
			continue;
		}

		if ("EFFECT" != Tokens[1])
		{
			continue;
		}

		bool FieldsValid = false;
		const auto Fields = Make_Fields(Tokens, 2u, FieldsValid);

		if (!FieldsValid)
		{
			strOutStatus = "Animation EFFECT row has an invalid or duplicate field.";
			return false;
		}

		const auto Payload = Fields.find("payload");
		const auto EffectRef = Fields.find("effectref");

		if (Fields.end() == Payload || Payload->second.empty() || Fields.end() == EffectRef ||
			"asset" != EffectRef->second)
		{
			continue;
		}

		if (bFilterToAvailableClips && !Is_AvailableClip(Tokens[0]))
		{
			continue;
		}

		ANIMATION_EFFECT_CUE Cue;
		Cue.strClipName = Tokens[0];
		Cue.strEffectAssetId = Payload->second;

		const auto Start = Fields.find("startms");

		if (Fields.end() == Start || !Parse_UInt(Start->second, Cue.iStartMs))
		{
			strOutStatus = "Animation EFFECT cue has an invalid startms.";
			return false;
		}

		Cue.iEndMs = Cue.iStartMs;

		const auto End = Fields.find("endms");

		if (Fields.end() != End && !Parse_UInt(End->second, Cue.iEndMs))
		{
			strOutStatus = "Animation EFFECT cue has an invalid endms.";
			return false;
		}

		const auto Anchor = Fields.find("anchor");

		if (Fields.end() != Anchor)
		{
			Cue.strAnchorSlotId = Anchor->second;
		}

		const auto Follow = Fields.find("follow");

		if (Fields.end() != Follow)
		{
			if ("follow" == Follow->second)
			{
				Cue.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
			}
			else if ("snapshot" == Follow->second)
			{
				Cue.eFollowPolicy = EFFECT_FOLLOW_POLICY::SNAPSHOT;
			}
			else
			{
				strOutStatus = "Animation EFFECT cue has an unknown follow policy.";
				return false;
			}
		}

		const auto Orientation = Fields.find("orientation");

		if (Fields.end() != Orientation)
		{
			if (Version < 6u)
			{
				strOutStatus = "Animation EFFECT orientation is only valid in version 6.";
				return false;
			}

			if ("anchor" == Orientation->second)
			{
				Cue.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
			}
			else if ("action_facing" == Orientation->second)
			{
				Cue.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ACTION_FACING;
			}
			else
			{
				strOutStatus = "Animation EFFECT cue has an unknown orientation policy.";
				return false;
			}
		}

		const auto Stop = Fields.find("stop");

		if (Fields.end() != Stop)
		{
			if ("natural" == Stop->second)
			{
				Cue.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
			}
			else if ("cue_end" == Stop->second)
			{
				Cue.eStopPolicy = EFFECT_STOP_POLICY::CUE_END;
			}
			else
			{
				strOutStatus = "Animation EFFECT cue has an unknown stop policy.";
				return false;
			}
		}

		if (!Read_Transform(Fields, Cue.LocalTransform) || Cue.iEndMs < Cue.iStartMs || Cue.strAnchorSlotId.empty() ||
			(EFFECT_ORIENTATION_POLICY::ACTION_FACING == Cue.eOrientationPolicy && "root" != Cue.strAnchorSlotId) ||
			!Is_AvailableClip(Cue.strClipName))
		{
			strOutStatus = "Animation EFFECT cue failed clip/time/transform validation.";
			return false;
		}

		if (EFFECT_STOP_POLICY::CUE_END == Cue.eStopPolicy && Cue.iEndMs <= Cue.iStartMs)
		{
			strOutStatus = "cue_end requires endms greater than startms.";
			return false;
		}

		const string Key = Cue.strClipName + "\n" + std::to_string(Cue.iStartMs) + "\n" + Cue.strEffectAssetId + "\n" +
						   Cue.strAnchorSlotId;

		// 판단 2. Keys의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Keys.insert(Key).second)
		{
			strOutStatus = "Duplicate Animation EFFECT cue.";
			return false;
		}

		if (!(pEffectAssetIds ? pEffectAssetIds->contains(Cue.strEffectAssetId)
							  : CEffectCatalog::Contains(Cue.strEffectAssetId)))
		{
			Staged.UnavailableEffectAssetIds.push_back(Cue.strEffectAssetId);
			continue;
		}

		Staged.Cues.push_back(std::move(Cue));
	}

	if (ActualRows != DeclaredRows)
	{
		strOutStatus = "Animation event row count does not match the header.";
		return false;
	}

	std::sort(
		Staged.Cues.begin(),
		Staged.Cues.end(),
		[](const ANIMATION_EFFECT_CUE& Left, const ANIMATION_EFFECT_CUE& Right)
		{
			return std::tie(Left.strClipName, Left.iStartMs, Left.strEffectAssetId, Left.strAnchorSlotId) <
				   std::tie(Right.strClipName, Right.iStartMs, Right.strEffectAssetId, Right.strAnchorSlotId);
		});
	std::sort(Staged.UnavailableEffectAssetIds.begin(), Staged.UnavailableEffectAssetIds.end());
	Staged.UnavailableEffectAssetIds.erase(
		std::unique(Staged.UnavailableEffectAssetIds.begin(), Staged.UnavailableEffectAssetIds.end()),
		Staged.UnavailableEffectAssetIds.end());

	if (nullptr != pOutReferencedClips)
	{
		vector<string> ReferencedClips(ReferencedClipSet.begin(), ReferencedClipSet.end());
		std::sort(ReferencedClips.begin(), ReferencedClips.end());
		*pOutReferencedClips = std::move(ReferencedClips);
	}

	OutDocument = std::move(Staged);
	strOutStatus = "Loaded " + std::to_string(OutDocument.Cues.size()) + " admitted animation Effect cues.";

	// 판단 3. OutDocument.UnavailableEffectAssetIds에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!OutDocument.UnavailableEffectAssetIds.empty())
	{
		strOutStatus +=
			" Isolated " + std::to_string(OutDocument.UnavailableEffectAssetIds.size()) +
			" unavailable exact catalog target(s); first: " + OutDocument.UnavailableEffectAssetIds.front() + ".";
	}

	return true;
}

// 호출 위치 · CAnimationEffectCueDocument::Load
// 입력 strAnimationAssetId로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutDocument로 옮긴다.
bool_t CAnimationEffectCueDocument::Load_Internal(
	const string& strAnimationAssetId,
	const vector<string>& AvailableClips,
	ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
	string& strOutStatus,
	const bool_t bFilterToAvailableClips,
	const unordered_set<string>* pEffectAssetIds)
{
	// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strAnimationAssetId.empty())
	{
		strOutStatus = "Animation asset ID is empty.";
		return false;
	}

	const std::filesystem::path Relative = std::filesystem::path(L"Animation") / L"Authored" /
										   std::filesystem::path(strAnimationAssetId) /
										   (std::filesystem::path(strAnimationAssetId).wstring() + L".animevents");
	const std::filesystem::path Path = CProjectDataRoot::Resolve(Relative);
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "Missing animation event document: " + Path.string();
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	ANIMATION_EFFECT_CUE_DOCUMENT Staged;

	// 판단 2. Load_Projectiles도 bFilterToAvailableClips를 사용하므로 먼저 Load_FromText의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Load_FromText(
			strAnimationAssetId,
			Text,
			AvailableClips,
			Staged,
			strOutStatus,
			bFilterToAvailableClips,
			nullptr,
			pEffectAssetIds))
	{
		return false;
	}

	/* The projectile document is optional; when it exists it must parse, so a
	broken one keeps the previous document instead of half a load. */
	if (!Load_Projectiles(
			strAnimationAssetId,
			AvailableClips,
			Staged.Projectiles,
			strOutStatus,
			bFilterToAvailableClips))
	{
		return false;
	}

	OutDocument = std::move(Staged);

	return true;
}
NS_END
