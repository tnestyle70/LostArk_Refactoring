#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "KoukuPresentationProductData.h"
#include "KoukuPatternData.h"
#include "EffectV2_Document.h"
#include "Loading_BossKoukuSaydon.h"
#include "RuntimeAssetRoot.h"
#include "ProjectDataRoot.h"

NS_BEGIN(Client::KoukuPresentation)

// 호출 위치 · KoukuPresentation::Text
// 제품 연출 JSON의 필수 키를 조회하고 누락되면 해석 오류를 보고한다.
const DATA_JSON_VALUE& Field(const DATA_JSON_VALUE& row, const char* key)
{
	const auto* value = row.Find(key);

	// 판단 1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
	if (!value)
	{
		throw runtime_error(string("Missing presentation field: ") + key);
	}

	return *value;
}

// 대표 호출 위치 · KoukuPresentation::Read_Resource
// 지정 필드가 제품 문서가 요구하는 문자열인지 확인해 읽는다.
string Text(const DATA_JSON_VALUE& row, const char* key, bool allowEmpty)
{
	const auto& value = Field(row, key);

	if (!value.Is_String() || value.Get_String().size() > 512u || (!allowEmpty && value.Get_String().empty()) ||
		value.Get_String().find('\0') != string::npos)
	{
		throw runtime_error(string("Invalid presentation string: ") + key);
	}

	return value.Get_String();
}

// 대표 호출 위치 · KoukuPresentation::UInt
// 제품 연출의 숫자 필드를 검증해 필요한 수치로 읽는다.
double Number(const DATA_JSON_VALUE& row, const char* key, double low, double high)
{
	const auto& value = Field(row, key);

	if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < low ||
		value.Get_Number() > high)
	{
		throw runtime_error(string("Invalid presentation number: ") + key);
	}

	return value.Get_Number();
}

// 대표 호출 위치 · KoukuPresentation::Read_Resource
// 제품 연출의 인덱스·시간 필드를 부호 없는 정수 범위에서 해석한다.
uint32_t UInt(const DATA_JSON_VALUE& row, const char* key, uint32_t low, uint32_t high)
{
	const double value = Number(row, key, low, high);

	if (std::floor(value) != value)
	{
		throw runtime_error(string("Presentation integer required: ") + key);
	}

	return static_cast<uint32_t>(value);
}

// 대표 호출 위치 · KoukuPresentation::Read_Resource
// 제품 문서의 벡터 성분들을 확인해 런타임 좌표값으로 옮긴다.
array<double, 3u> Vector(const DATA_JSON_VALUE& row, const char* key, double low, double high)
{
	const auto& value = Field(row, key);

	// 판단 1. 공간 벡터는 숫자 세 개가 모두 유한하고 담을 수 있는 범위여야 한다. 부분적으로 올바른 좌표를 적용하면
	// 장면의 기준축이 깨진다.
	if (!value.Is_Array() || value.Get_Array().size() != 3u)
	{
		throw runtime_error(string("Presentation vector required: ") + key);
	}

	array<double, 3u> result{};

	for (size_t index = 0; index < result.size(); ++index)
	{
		const auto& part = value.Get_Array()[index];

		if (!part.Is_Number() || !std::isfinite(part.Get_Number()) || part.Get_Number() < low ||
			part.Get_Number() > high)
		{
			throw runtime_error(string("Invalid presentation vector: ") + key);
		}

		result[index] = part.Get_Number();
	}

	return result;
}

// 호출 위치 · KoukuPresentation::Read_Resource
// 기록된 연출 종류 문자열을 런타임이 분기할 종류로 변환한다.
KIND Read_Kind(const string& kind)
{
	// 판단 1. 연출 종류 문자열이 내려갈 재생기를 결정한다. 등록된 이름을 명시적으로 해석해 사운드나 자막을 이펙트
	// 발생으로 잘못 준비하지 않는다.
	if (kind == "EFFECT")
	{
		return KIND::EFFECT;
	}

	if (kind == "SOUND")
	{
		return KIND::SOUND;
	}

	if (kind == "SUBTITLE")
	{
		return KIND::SUBTITLE;
	}

	if (kind == "CAMERA")
	{
		return KIND::CAMERA;
	}

	if (kind == "COLLIDER")
	{
		return KIND::COLLIDER;
	}

	if (kind == "LIGHT")
	{
		return KIND::LIGHT;
	}

	if (kind == "SCENE_PROFILE")
	{
		return KIND::SCENE_PROFILE;
	}

	throw runtime_error("Unsupported presentation kind: " + kind);
}

// 원소·조명·사운드 이벤트·자막·월드 트랙은 같은 ASCII ID 규칙을 따른다. 경로인 사운드 자산은 별도로 확인한다.
static bool Is_StablePresentationId(const string& id)
{
	if (id.empty() || id.size() > 128u || id == "." || id == "..")
	{
		return false;
	}

	for (const unsigned char c : id)
	{
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
			c == '.')
		{
			continue;
		}

		return false;
	}

	return true;
}

// Parse_ProductRoot에서 같은 원본을 참조하는 여러 배치가 공유할 정의를 만든다.
// resourceDurationMs는 원본 길이다. 배치마다 달라지는 startMs와 durationMs는 Read_Occurrence에서 읽는다.
RESOURCE Read_Resource(const DATA_JSON_VALUE& row)
{
	RESOURCE resource;
	resource.strResourceId = Text(row, "resourceId");
	resource.strDisplayName = resource.strResourceId;
	resource.eKind = Read_Kind(Text(row, "kind"));
	resource.strAssetId = Text(row, "assetId", resource.eKind == KIND::COLLIDER);

	if (row.Find("soundEvent"))
	{
		resource.strSoundEvent = Text(row, "soundEvent", true);
	}

	if (const auto* subtitle = row.Find("subtitleText"))
	{
		// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!subtitle->Is_String())
		{
			throw runtime_error("Invalid Subtitle text type.");
		}

		resource.strSubtitleText = subtitle->Get_String();
	}

	if (row.Find("subtitlePosition"))
	{
		resource.strSubtitlePosition = Text(row, "subtitlePosition");
	}

	resource.strResourceKind = Text(row, "resourceKind", resource.eKind != KIND::EFFECT);

	if (row.Find("elementId"))
	{
		resource.strElementId = Text(row, "elementId", true);
	}

	resource.iDurationMs = UInt(row, "resourceDurationMs", 1u, MAX_TIMELINE_MS);
	resource.Collider.strShape = Text(row, "shape");
	resource.Collider.HalfExtents = Vector(row, "halfExtents", 0.001, 100000.0);
	resource.Collider.fRadiusM = Number(row, "radiusM", 0.001, 100000.0);

	if (row.Find("innerRadiusM"))
	{
		resource.Collider.fInnerRadiusM = Number(row, "innerRadiusM", 0.0, resource.Collider.fRadiusM);
	}

	// 판단 2. 안쪽 반경은 원과 부채꼴에만 허용하며 바깥 반경보다 작아야 한다.
	if (resource.Collider.fInnerRadiusM >= resource.Collider.fRadiusM ||
		(resource.Collider.fInnerRadiusM > 0.0 &&
		 (resource.eKind != KIND::COLLIDER ||
		  (resource.Collider.strShape != "CIRCLE" && resource.Collider.strShape != "SECTOR"))))
	{
		throw runtime_error("Invalid Collider inner radius");
	}

	resource.Collider.fHalfAngleDegrees =
		Number(row, "halfAngleDegrees", resource.Collider.strShape == "REVERSE_SECTOR" ? 0.0 : 0.001, 180.0);

	const bool v1 = resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT";

	if ((resource.eKind == KIND::EFFECT && resource.strResourceKind != "GROUP" && resource.strResourceKind != "LEAF" &&
		 !v1) ||
		(resource.Collider.strShape != "BOX" && resource.Collider.strShape != "SECTOR" &&
		 resource.Collider.strShape != "REVERSE_SECTOR" && resource.Collider.strShape != "CIRCLE" &&
		 resource.Collider.strShape != "CYLINDER"))
	{
		throw runtime_error("Invalid presentation resource type: " + resource.strResourceId);
	}

	if (resource.eKind == KIND::EFFECT && !CEffectV2Document::Is_ValidEffectId(resource.strAssetId))
	{
		throw runtime_error("Invalid Effect identity: " + resource.strAssetId);
	}

	if ((resource.strResourceKind == "V1_ELEMENT" && !Is_StablePresentationId(resource.strElementId)) ||
		(resource.strResourceKind != "V1_ELEMENT" && !resource.strElementId.empty()))
	{
		throw runtime_error("Invalid Effect element identity: " + resource.strElementId);
	}

	if (resource.eKind == KIND::LIGHT &&
		(!resource.strResourceKind.empty() || !Is_StablePresentationId(resource.strAssetId)))
	{
		throw runtime_error("Invalid Light resource identity: " + resource.strAssetId);
	}

	if (!resource.strSoundEvent.empty() &&
		(resource.eKind != KIND::SOUND || !Is_StablePresentationId(resource.strSoundEvent)))
	{
		throw runtime_error("Invalid Sound event identity: " + resource.strSoundEvent);
	}

	if ((resource.eKind == KIND::SUBTITLE &&
		 (!Is_StablePresentationId(resource.strAssetId) || !resource.strResourceKind.empty() ||
		  !RESOURCE::Is_ValidSubtitleText(resource.strSubtitleText))) ||
		(resource.eKind != KIND::SUBTITLE &&
		 (!resource.strSubtitleText.empty() || resource.strSubtitlePosition != "NORMAL")) ||
		(resource.strSubtitlePosition != "NORMAL" && resource.strSubtitlePosition != "UPPER"))
	{
		throw runtime_error("Invalid Subtitle resource: " + resource.strResourceId);
	}

	if (resource.eKind == KIND::SOUND &&
		(resource.strAssetId.rfind("Sound/", 0u) != 0u || CRuntimeAssetRoot::Resolve(resource.strAssetId).empty()))
	{
		throw runtime_error("Invalid Sound asset ID: " + resource.strAssetId);
	}

	if (resource.eKind == KIND::COLLIDER && !resource.strAssetId.empty())
	{
		throw runtime_error("Collider presentation cannot name an asset.");
	}

	return resource;
}

// 끝 점이 생략된 정적 박스는 시작 위치와 크기를 그대로 유지한다.
static void Read_OccurrenceTransform(const DATA_JSON_VALUE& row, KIND kind, OCCURRENCE& box)
{
	box.Transform.PositionOffset = Vector(row, "positionOffset", -100000.0, 100000.0);
	box.Transform.RotationDegrees = Vector(row, "rotationDegrees", -100000.0, 100000.0);
	box.Transform.Scale = Vector(row, "scale", 0.001, 100000.0);
	box.ColliderMotion.ColliderEndPositionOffset = box.Transform.PositionOffset;
	box.ColliderMotion.ColliderEndScale = box.Transform.Scale;

	// 조건부 연출에서 다른 발생의 생성 위치를 빌리지 않는 경우 빈 문자열도 허용한다.
	if (row.Find("anchorPresentationOccurrenceId"))
	{
		box.Anchor.strAnchorPresentationOccurrenceId = Text(row, "anchorPresentationOccurrenceId", true);
	}

	if (!box.Anchor.strAnchorPresentationOccurrenceId.empty() && kind != KIND::COLLIDER && kind != KIND::EFFECT)
	{
		throw runtime_error("Only Collider or Effect can reference an Effect birth anchor.");
	}

	if (row.Find("colliderMotion"))
	{
		box.ColliderMotion.strColliderMotion = Text(row, "colliderMotion");
	}

	if (row.Find("colliderEndPositionOffset"))
	{
		box.ColliderMotion.ColliderEndPositionOffset = Vector(row, "colliderEndPositionOffset", -100000.0, 100000.0);
	}

	if (row.Find("colliderEndScale"))
	{
		box.ColliderMotion.ColliderEndScale = Vector(row, "colliderEndScale", 0.001, 100000.0);
	}

	if ((box.ColliderMotion.strColliderMotion != "STATIC" && box.ColliderMotion.strColliderMotion != "LINEAR") ||
		(box.ColliderMotion.strColliderMotion != "STATIC" && kind != KIND::COLLIDER))
	{
		throw runtime_error("Collider motion requires a Collider occurrence and STATIC/LINEAR type.");
	}
}

// 패턴에서 박스가 시작하는 시각과 해당 음원·이펙트 안에서 읽기 시작할 시각은 독립적이다.
static void Read_OccurrenceMedia(const DATA_JSON_VALUE& row, KIND kind, OCCURRENCE& box)
{
	// 판단 1. 장면 프로필은 blendMs를 fadeInMs에 담는다. 이 전환 길이는 박스 수명보다 길 수 있다.
	box.Effect.iFadeInMs = UInt(row, "fadeInMs", 0u, kind == KIND::SCENE_PROFILE ? MAX_TIMELINE_MS : box.iDurationMs);
	box.Effect.iFadeOutMs = UInt(row, "fadeOutMs", 0u, box.iDurationMs);

	if (kind != KIND::SCENE_PROFILE && box.Effect.iFadeInMs + box.Effect.iFadeOutMs > box.iDurationMs)
	{
		throw runtime_error("Presentation fades exceed the occurrence.");
	}

	box.Effect.fDissolveStart = Number(row, "dissolveStart", 0.0, 1.0);
	box.Effect.fDissolveEnd = Number(row, "dissolveEnd", 0.0, 1.0);

	if (box.Effect.fDissolveStart > box.Effect.fDissolveEnd)
	{
		throw runtime_error("Presentation dissolve interval is reversed.");
	}

	// 판단 2. 0은 오프셋 미사용이다. 이펙트의 원본 시작점은 원본 종료 시각을 포함하지 않는다.
	box.Sound.fVolume = Number(row, "volume", 0.0, 1.0);

	if (row.Find("soundSourceStartMs"))
	{
		box.Sound.iSoundSourceStartMs = UInt(row, "soundSourceStartMs", 0u, MAX_TIMELINE_MS);
	}

	if (box.Sound.iSoundSourceStartMs && kind != KIND::SOUND)
	{
		throw runtime_error("Sound Source In requires SOUND.");
	}

	if (row.Find("effectSourceStartMs"))
	{
		box.Effect.iEffectSourceStartMs = UInt(row, "effectSourceStartMs", 0u, MAX_TIMELINE_MS);
	}

	if (box.Effect.iEffectSourceStartMs &&
		(kind != KIND::EFFECT ||
		 box.Effect.iEffectSourceStartMs >= UInt(row, "resourceDurationMs", 1u, MAX_TIMELINE_MS)))
	{
		throw runtime_error("Effect Source In must be inside an Effect resource lifetime.");
	}

	if (row.Find("brightnessMultiplier"))
	{
		box.Effect.fBrightnessMultiplier = Number(row, "brightnessMultiplier", 0.0, 16.0);
	}

	const auto& follow = Field(row, "followBoss");

	if (!follow.Is_Boolean())
	{
		throw runtime_error("followBoss must be Boolean.");
	}

	box.Anchor.bFollowBoss = follow.Get_Boolean();
}

// 원본 재생을 늘리거나 반복하는 방법과 키별로 직접 지정하는 방법을 구별한다.
static void Read_EffectClock(const DATA_JSON_VALUE& row, KIND kind, OCCURRENCE& box)
{
	if (const auto* fit = row.Find("fitEffectToDuration"))
	{
		if (!fit->Is_Boolean())
		{
			throw runtime_error("fitEffectToDuration must be Boolean.");
		}

		box.Effect.bFitEffectToDuration = fit->Get_Boolean();

		if (box.Effect.bFitEffectToDuration &&
			(kind != KIND::EFFECT || (Field(row, "resourceKind").Get_String() != "V1_EFFECT" &&
									  Field(row, "resourceKind").Get_String() != "V1_ELEMENT")))
		{
			throw runtime_error("Fit Effect lifetime requires a V1 Effect resource.");
		}
	}

	if (const auto* loop = row.Find("loopEffectToDuration"))
	{
		if (!loop->Is_Boolean())
		{
			throw runtime_error("loopEffectToDuration must be Boolean.");
		}

		box.Effect.bLoopEffectToDuration = loop->Get_Boolean();

		if (box.Effect.bLoopEffectToDuration && (box.Effect.bFitEffectToDuration || kind != KIND::EFFECT ||
												 (Field(row, "resourceKind").Get_String() != "V1_EFFECT" &&
												  Field(row, "resourceKind").Get_String() != "V1_ELEMENT")))
		{
			throw runtime_error("Loop Effect lifetime requires a V1 Effect without time stretching.");
		}
	}

	if (const auto* clock = row.Find("effectSourceTimeKeys"))
	{
		// 판단 1. 빈 배열은 기본 시계를 뜻하고 키 하나로는 보간할 구간을 만들 수 없다.
		if (!clock->Is_Array() || clock->Get_Array().size() == 1u || clock->Get_Array().size() > 4096u)
		{
			throw runtime_error("Effect source clock requires an empty array or 2..4096 keys.");
		}

		// 판단 2. 배열 순서를 보존한다. 정렬해 버리면 거꾸로 기록된 입력을 나중에 발견할 수 없다.
		for (const auto& key : clock->Get_Array())
		{
			if (!key.Is_Object() || key.Get_Object().size() != 2u)
			{
				throw runtime_error("Effect source clock key requires timeMs and sourceMs.");
			}

			box.Effect.EffectSourceTimeKeys.push_back(
				{Number(key, "timeMs", 0., MAX_TIMELINE_MS), Number(key, "sourceMs", 0., MAX_TIMELINE_MS)});
		}
	}
}

// 서버가 마리오에 입장시킨 로컬 플레이어에게만 특정 커튼을 숨길 수 있다.
static void Read_VisibilityFlags(const DATA_JSON_VALUE& row, KIND kind, OCCURRENCE& box)
{
	if (const auto* suppress = row.Find("suppressLocalMario"))
	{
		if (!suppress->Is_Boolean())
		{
			throw runtime_error("suppressLocalMario must be Boolean.");
		}

		box.bSuppressLocalMario = suppress->Get_Boolean();

		if (box.bSuppressLocalMario && (kind != KIND::EFFECT || Text(row, "resourceKind") != "LEAF" ||
										Text(row, "assetId") != "boss.kouku.curtain_1"))
		{
			throw runtime_error("Local Mario suppression requires the outside-arena curtain Effect.");
		}
	}

	if (const auto* debug = row.Find("debugRender"))
	{
		if (!debug->Is_Boolean())
		{
			throw runtime_error("debugRender must be Boolean.");
		}

		box.bDebugRender = debug->Get_Boolean();
	}
}

// MAP은 고정 좌표, WORLD는 오브젝트다. 본과 발생 ID를 어느 기준으로 해석할지 검사한다.
static void Read_OccurrenceAnchor(const DATA_JSON_VALUE& row, KIND kind, OCCURRENCE& box)
{
	box.Anchor.strBone = Text(row, "bone", true);

	if (row.Find("boneTarget"))
	{
		box.Anchor.strBoneTarget = Text(row, "boneTarget");
	}

	if (box.Anchor.strBoneTarget != "BODY" && box.Anchor.strBoneTarget != "WEAPON")
	{
		throw runtime_error("Presentation boneTarget is unsupported.");
	}

	if (box.Anchor.strBone.size() > 128u)
	{
		throw runtime_error("Presentation bone is too long.");
	}

	if (row.Find("anchorKind"))
	{
		box.Anchor.strAnchorKind = Text(row, "anchorKind");
	}

	if (row.Find("worldId"))
	{
		box.Anchor.strWorldId = Text(row, "worldId", true);
	}

	if (row.Find("worldOccurrenceId"))
	{
		box.Anchor.strWorldOccurrenceId = Text(row, "worldOccurrenceId", true);
	}

	if (row.Find("worldEffectTrackId"))
	{
		box.Anchor.strWorldEffectTrackId = Text(row, "worldEffectTrackId", true);
	}

	if (row.Find("worldEmissionIndex"))
	{
		box.Anchor.iWorldEmissionIndex = UInt(row, "worldEmissionIndex", 0u, 127u);
	}

	if (box.Anchor.strAnchorKind != "BOSS" && box.Anchor.strAnchorKind != "WORLD" &&
		!(kind == KIND::LIGHT && (box.Anchor.strAnchorKind == "MAP" || box.Anchor.strAnchorKind == "PLAYER")) &&
		!((kind == KIND::EFFECT || kind == KIND::COLLIDER || kind == KIND::SUBTITLE || kind == KIND::SOUND) &&
		  box.Anchor.strAnchorKind == "MAP"))
	{
		throw runtime_error("Presentation anchorKind is unsupported.");
	}

	if (kind == KIND::SUBTITLE && (box.Anchor.strAnchorKind != "MAP" || box.Anchor.bFollowBoss ||
								   !box.Anchor.strBone.empty() || !box.Anchor.strWorldId.empty() ||
								   !box.Anchor.strWorldOccurrenceId.empty() || box.Anchor.iWorldEmissionIndex != 0u))
	{
		throw runtime_error("Subtitle requires a fixed MAP anchor without a bone or World occurrence.");
	}

	// 조명 크기는 조명 정의에 있다. 박스의 축별 배율로 다시 확대하지 않는다.
	if (kind == KIND::LIGHT && ((box.Anchor.strAnchorKind != "WORLD" && !box.Anchor.strWorldId.empty()) ||
								box.Transform.Scale != array<double, 3u>{1.0, 1.0, 1.0} ||
								(box.Anchor.strAnchorKind != "BOSS" && !box.Anchor.strBone.empty()) ||
								(box.Anchor.strAnchorKind == "PLAYER" && !box.Anchor.bFollowBoss)))
	{
		throw runtime_error("Invalid Light anchor, scale or bone.");
	}

	if ((kind == KIND::EFFECT || kind == KIND::COLLIDER || kind == KIND::SOUND) && box.Anchor.strAnchorKind == "MAP" &&
		(box.Anchor.bFollowBoss || !box.Anchor.strBone.empty() || box.Anchor.strBoneTarget != "BODY" ||
		 !box.Anchor.strWorldId.empty() || !box.Anchor.strWorldOccurrenceId.empty() ||
		 ((kind == KIND::COLLIDER || kind == KIND::SOUND) && box.Anchor.iWorldEmissionIndex != 0u)))
	{
		throw runtime_error("MAP Effect/Collider/Sound requires a fixed position without a bone or World occurrence.");
	}

	if ((kind == KIND::EFFECT || kind == KIND::LIGHT || kind == KIND::COLLIDER) &&
		box.Anchor.strAnchorKind == "WORLD" && box.Anchor.strWorldId.empty())
	{
		throw runtime_error(
			"World Object anchor needs a worldId; fixed world coordinates use MAP: " + box.strOccurrenceId);
	}

	if (box.Anchor.strBoneTarget == "WEAPON" && ((kind != KIND::COLLIDER && kind != KIND::EFFECT) ||
												 box.Anchor.strAnchorKind != "BOSS" || box.Anchor.strBone.empty()))
	{
		throw runtime_error("WEAPON bone target needs a Boss Collider/Effect and a named weapon bone.");
	}

	if (row.Find("boneRotation"))
	{
		box.Anchor.strBoneRotation = Text(row, "boneRotation");
	}

	const bool worldBoneCollider = kind == KIND::COLLIDER && box.Anchor.strAnchorKind == "WORLD" &&
								   box.Anchor.bFollowBoss && box.Anchor.strBoneTarget == "BODY" &&
								   !box.Anchor.strBone.empty();

	if (!box.Anchor.strWorldEffectTrackId.empty() &&
		(!worldBoneCollider || box.Anchor.strBoneRotation != "BONE" || box.Anchor.strWorldOccurrenceId.empty() ||
		 !Is_StablePresentationId(box.Anchor.strWorldEffectTrackId)))
	{
		throw runtime_error(
			"World Effect track requires an exact World occurrence and following WORLD BODY bone Collider with BONE rotation.");
	}

	if (box.Anchor.strAnchorKind == "WORLD" && !box.Anchor.strBone.empty() && !worldBoneCollider)
	{
		throw runtime_error("WORLD bone requires a following BODY Collider: " + box.strOccurrenceId);
	}

	if (box.Anchor.strBoneRotation != "TARGET_YAW" &&
		(box.Anchor.strBoneRotation != "BONE" ||
		 (!worldBoneCollider &&
		  ((kind != KIND::EFFECT && kind != KIND::COLLIDER) || box.Anchor.strAnchorKind != "BOSS" ||
		   box.Anchor.strBone.empty() || (kind == KIND::COLLIDER && !box.Anchor.bFollowBoss)))))
	{
		throw runtime_error(
			"Bone rotation needs a Boss Effect or following Collider and a named bone: " + box.strOccurrenceId);
	}
}

// Parse_ProductRoot가 같은 JSON 행에서 원본 정의를 읽고 이 함수를 호출한다.
// 배치 하나를 끝까지 검사한 뒤 반환하므로 예외가 나면 미완성 박스가 재생 목록에 섞이지 않는다.
OCCURRENCE Read_Occurrence(const DATA_JSON_VALUE& row, uint32_t durationMs, KIND kind)
{
	OCCURRENCE box;
	box.strOccurrenceId = Text(row, "occurrenceId");
	box.strResourceId = Text(row, "resourceId");

	// 판단 1. 시작을 패턴 안으로 제한한 뒤 남은 시간과 길이를 비교한다. 패턴 끝에서 정확히 끝날 수 있다.
	box.iStartMs = UInt(row, "startMs", 0u, durationMs);
	box.iDurationMs = UInt(row, "durationMs", 1u, durationMs);

	if (box.iDurationMs > durationMs - box.iStartMs)
	{
		throw runtime_error("Presentation occurrence exceeds its pattern.");
	}

	Read_OccurrenceTransform(row, kind, box);
	Read_OccurrenceMedia(row, kind, box);
	Read_EffectClock(row, kind, box);
	Read_VisibilityFlags(row, kind, box);
	Read_OccurrenceAnchor(row, kind, box);

	// 판단 2. 키의 양 축과 부착 방식은 위에서 읽은 시간·원본·기준 위치가 모두 있어야 함께 검증할 수 있다.
	if (!box.Effect.EffectSourceTimeKeys.empty() &&
		(kind != KIND::EFFECT ||
		 (Text(row, "resourceKind") != "GROUP" && Text(row, "resourceKind") != "LEAF" &&
		  Text(row, "resourceKind") != "V1_EFFECT" && Text(row, "resourceKind") != "V1_ELEMENT") ||
		 !box.Has_ValidEffectSourceTimeKeys(UInt(row, "resourceDurationMs", 1u, MAX_TIMELINE_MS))))
	{
		throw runtime_error("Invalid fixed MAP Effect source clock.");
	}

	return box;
}

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Reload_Product
// 제품 문서 루트에서 패턴·연출 데이터를 읽어 샘플러가 사용할 입력을 구성한다.
DATA_JSON_VALUE Read_ProductPresentationRoot(const string* supplied)
{
	// 판단 1. 준비 중에 전달받은 바이트가 있으면 자산 서비스의 잠금을 다시 얻지 않는다.
	// 전달본, 승인된 초안이 모두 없을 때만 디스크에서 읽는다.
	const auto admitted = supplied ? shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT>{}
								   : CLoading_BossKoukuSaydon::Get_AdmittedDraftProduct();

	if (admitted)
	{
		supplied = &admitted->PresentationJson;
	}

	string text;

	if (supplied)
	{
		if (supplied->empty() || supplied->size() > 16u * 1024u * 1024u)
		{
			throw runtime_error("Draft Product presentation is empty or oversized.");
		}

		text = *supplied;
	}
	else
	{
		const auto path = CProjectDataRoot::Resolve("Animation/Authored/KoukuSaydon/KoukuSaydon.patternbindings.json");
		error_code error;
		const auto bytes = std::filesystem::file_size(path, error);

		if (error || bytes > 16u * 1024u * 1024u)
		{
			throw runtime_error("KoukuSaydon Product presentation is missing or oversized.");
		}

		ifstream input(path, std::ios::binary);
		text.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

		if (!input || input.bad() || text.size() != bytes)
		{
			throw runtime_error("KoukuSaydon Product presentation read failed.");
		}
	}

	DATA_JSON_VALUE root;
	string parseStatus;

	// 판단 2. JSON 문법과 루트 형식, 보스 ID까지 통과해야 패턴별 해석으로 넘어간다.
	if (!CDataJson::Parse(text, root, parseStatus) || !root.Is_Object())
	{
		throw runtime_error("KoukuSaydon Product parse failed: " + parseStatus);
	}

	if (Text(root, "schema") != "lostark.kouku-saydon-pattern-bindings" || UInt(root, "formatVersion", 1u, 1u) != 1u ||
		Text(root, "bossArchetypeId") != "BOSS_KOUKUSAYDON_G1_KOUKU")
	{
		throw runtime_error("KoukuSaydon Product presentation header is incompatible.");
	}

	return root;
}

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot
// 제품의 재생 창이 지원되는 시간·대상 조건을 충족하는지 확인한다.
bool Admit_PresentationWindow(
	vector<PRESENTATION_WINDOW>& windows, KIND kind, double startMs, double endMs, const string& owner)
{
	const auto start = static_cast<int64_t>(std::llround(startMs * 30.0));
	const auto end = static_cast<int64_t>(std::llround(endMs * 30.0));

	// 판단 1. 같은 종류의 연출 구간을 서로 다른 소유자가 겹쳐 점유하는지 확인한다. 같은 소유자와 별개 채널은 이 충돌에
	// 포함하지 않는다.
	for (const auto& window : windows)
	{
		if (window.kind == kind && window.owner != owner && start < window.endSubtick && window.startSubtick < end)
		{
			return false;
		}
	}

	windows.push_back({kind, start, end, owner});

	return true;
}

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_Preview
uint32_t Pattern_Duration(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	// 판단 1. 제품 패턴의 재생 종료 경계를 계산해 샘플링 가능한 기간을 결정한다.
	uint64_t stageDuration = 0;

	for (const auto& stage : pattern.Stages)
	{
		stageDuration += stage.iDurationMs;
	}

	uint64_t duration = (std::max)(stageDuration, uint64_t(pattern.iDurationMs));

	for (const auto& row : pattern.LogicOccurrences)
	{
		duration = (std::max)(duration, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	for (const auto& row : pattern.SummonOccurrences)
	{
		duration = (std::max)(duration, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	for (const auto& row : pattern.PresentationOccurrences)
	{
		duration = (std::max)(duration, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	for (const auto& row : pattern.SceneProfileOccurrences)
	{
		duration = (std::max)(duration, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	for (const auto& row : pattern.WorldOccurrences)
	{
		duration = (std::max)(duration, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	return static_cast<uint32_t>((std::min)(duration, uint64_t(MAX_TIMELINE_MS)));
}
NS_END
