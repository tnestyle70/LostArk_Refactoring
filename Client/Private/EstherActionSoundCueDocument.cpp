#include "EstherActionSoundCueDocument.h"
#include "Client_StdDefines.h"
#include "CombatHUDViewModel.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include <cctype>

vector<Client::ESTHER_ACTION_SOUND_CUE> Client::CEstherActionSoundCueDocument::s_Cues;
vector<uint64_t> Client::CEstherActionSoundCueDocument::s_PlayingSoundHandles;
uint32_t Client::CEstherActionSoundCueDocument::s_iFixedTickHz = 30u;
bool_t Client::CEstherActionSoundCueDocument::s_bLoaded = false;

// 대표 호출 위치 · CEstherActionSoundCueDocument::Play_Due
// listener.iMarioStage 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
static bool_t Is_EstherSoundAudience()
{
	const auto& listener = CCombatHUDViewModel::Get().Get_Player();

	return !listener.isValid || listener.isPreview || listener.iMarioStage == 0u;
}

// 대표 호출 위치 · ReadString
// value가 비어 있는 경우 또는 value.size() 값이 96u 초과인 경우 false를 반환한다. value에 empty를 전달한다.
static bool_t IsStableId(const string& value)
{
	if (value.empty() || value.size() > 96u)
	{
		return false;
	}

	for (const unsigned char character : value)
	{
		// 판단 1. 길이가 맞아도 경로 구분자나 임의 문자가 섞이면 문서 간 키로 사용할 수 없다. ID에 허용한 문자만 통과시킨다.
		if (!std::isalnum(character) && '_' != character && '-' != character && '.' != character)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CEstherActionSoundCueDocument::Load
// JSON 항목에서 문자열 값을 읽어 output에 기록한다.
static bool_t ReadString(const DATA_JSON_VALUE& object, const char_t* key, string& output)
{
	const DATA_JSON_VALUE* value = object.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || !IsStableId(value->Get_String()))
	{
		return false;
	}

	output = value->Get_String();

	return true;
}

// 호출 위치 · CEstherActionSoundCueDocument::Load
// JSON 항목에서 숫자 값을 읽어 output에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t ReadU32(const DATA_JSON_VALUE& object, const char_t* key, uint32_t& output)
{
	const DATA_JSON_VALUE* value = object.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()) || value->Get_Number() < 0.0 ||
		value->Get_Number() > static_cast<double>((numeric_limits<uint32_t>::max)()) ||
		std::floor(value->Get_Number()) != value->Get_Number())
	{
		return false;
	}

	output = static_cast<uint32_t>(value->Get_Number());

	return true;
}

// 호출 위치 · CEstherActionSoundCueDocument::Load
// value의 "PLAYER_ACTION" 토큰을 ESTHER_ACTION_SOUND_OWNER_KIND::PLAYER_ACTION로 해석해 output에 기록한다.
static bool_t Parse_OwnerKind(const string& value, ESTHER_ACTION_SOUND_OWNER_KIND& output)
{
	if ("PLAYER_ACTION" == value)
	{
		output = ESTHER_ACTION_SOUND_OWNER_KIND::PLAYER_ACTION;
	}
	else if ("NPC_ACTION" == value)
	{
		output = ESTHER_ACTION_SOUND_OWNER_KIND::NPC_ACTION;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 위치 · CEstherActionSoundCueDocument::Load
// value에 “.wav”, “..” 표기를 결합해 파일 경로를 구성한다.
static bool_t Is_ResourceSoundId(const string& value)
{
	// 판단 1. CEstherActionSoundCueDocument::Load에서 이 반환값을 받으면 strOutStatus 값을 갱신한다.
	if (value.rfind("Sound/", 0u) != 0u || value.size() < 5u || value.substr(value.size() - 4u) != ".wav" ||
		value.find("..") != string::npos || std::filesystem::path(value).is_absolute())
	{
		return false;
	}

	return true;
}

// 호출 위치 · CEstherActionSoundCueDocument::Play_Due
// strOwnerId, strActionId에 보관한 항목을 비운다.
void Client::ESTHER_ACTION_SOUND_PLAYBACK_STATE::Reset()
{
	eOwnerKind = ESTHER_ACTION_SOUND_OWNER_KIND::END;
	strOwnerId.clear();
	strActionId.clear();
	iActionStartTick = 0u;
	AttemptedCueIds.clear();
}

NS_BEGIN(Client)
// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs
// path 경로를 바이너리 스트림 input으로 열어 읽는다. root에서 "schema"에 대응하는 항목을 찾는다.
bool_t CEstherActionSoundCueDocument::Load(string& strOutStatus)
{
	const std::filesystem::path path = CProjectDataRoot::Resolve("Sound/EstherActionSoundCues.json");
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		strOutStatus = "EstherActionSoundCues.json not found.";
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. ReadU32도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) || !root.Is_Object() || 4u != root.Get_Object().size())
	{
		strOutStatus = parseError.empty() ? "Esther action Sound root is not an exact JSON object." : parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = root.Find("schema");
	const DATA_JSON_VALUE* version = root.Find("formatVersion");
	const DATA_JSON_VALUE* cues = root.Find("cues");
	uint32_t fixedTickHz = 0u;

	// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == schema || !schema->Is_String() || "lostark.esther-action-sound-cues" != schema->Get_String() ||
		nullptr == version || !version->Is_Number() || 1.0 != version->Get_Number() ||
		!ReadU32(root, "fixedTickHz", fixedTickHz) || 30u != fixedTickHz || nullptr == cues || !cues->Is_Array() ||
		cues->Get_Array().empty())
	{
		strOutStatus = "Esther action Sound schema/version/tick contract is invalid.";
		return false;
	}

	set<string> cueIds;
	vector<ESTHER_ACTION_SOUND_CUE> staged;
	staged.reserve(cues->Get_Array().size());

	// 판단 3. cues->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : cues->Get_Array())
	{
		// 판단 3-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!value.Is_Object() || 11u != value.Get_Object().size())
		{
			strOutStatus = "Esther action Sound cue fields are not exact.";
			return false;
		}

		ESTHER_ACTION_SOUND_CUE cue;
		string ownerKind;
		const DATA_JSON_VALUE* volume = value.Find("volume");
		const DATA_JSON_VALUE* once = value.Find("once");

		// 판단 3-2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 volume의 JSON 형식을 먼저 확인한다.
		// 실패 조건 1. 에스더 행동의 사운드 큐는 발생 ID와 재생 자산·시각을 함께 검증한다.
		// 실패 조건 2. 같은 큐 ID가 두 번 나오면 하나의 발생을 두 번 재생할 수 있어 거절한다.
		if (!ReadString(value, "cueId", cue.strCueId) || !ReadString(value, "ownerKind", ownerKind) ||
			!Parse_OwnerKind(ownerKind, cue.eOwnerKind) || !ReadString(value, "ownerId", cue.strOwnerId) ||
			!ReadString(value, "actionId", cue.strActionId) ||
			!ReadString(value, "catalogOwnerId", cue.strCatalogOwnerId) ||
			!ReadString(value, "soundEvent", cue.strSoundEvent) || !ReadU32(value, "startMs", cue.iStartMs) ||
			!ReadU32(value, "lateToleranceMs", cue.iLateToleranceMs) || nullptr == volume || !volume->Is_Number() ||
			!std::isfinite(volume->Get_Number()) || volume->Get_Number() <= 0.0 || volume->Get_Number() > 1.0 ||
			nullptr == once || !once->Is_Boolean() || !once->Get_Boolean() ||
			!ReadString(value, "timingBasis", cue.strTimingBasis) ||
			("PROJECT_TUNED_EDGE" != cue.strTimingBasis && "SOURCE_SUMMONS_SEQUENCE" != cue.strTimingBasis) ||
			cue.iStartMs > 600000u || cue.iLateToleranceMs > 10000u || !cueIds.insert(cue.strCueId).second)
		{
			strOutStatus = "Esther action Sound cue is invalid or duplicated.";
			return false;
		}

		cue.fVolume = static_cast<f32_t>(volume->Get_Number());
		cue.bOnce = true;

		if ((ESTHER_ACTION_SOUND_OWNER_KIND::PLAYER_ACTION == cue.eOwnerKind &&
			 ("PLAYER" != cue.strOwnerId || "ESTHER_CAST" != cue.strActionId)) ||
			(ESTHER_ACTION_SOUND_OWNER_KIND::NPC_ACTION == cue.eOwnerKind &&
			 (cue.strOwnerId.rfind("NPC_", 0u) != 0u || "esther.strike" != cue.strActionId)))
		{
			strOutStatus = "Esther action Sound owner/action tuple is invalid.";
			return false;
		}

		const vector<string>& variants = CSoundCueCatalog::Find_Variants(cue.strCatalogOwnerId, cue.strSoundEvent);

		// 판단 3-3. variants에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (variants.empty())
		{
			strOutStatus = "Esther action Sound event has no catalog variants: " + cue.strSoundEvent;
			return false;
		}

		for (const string& variant : variants)
		{
			if (!Is_ResourceSoundId(variant))
			{
				strOutStatus = "Esther action Sound variant is not a Resources-relative WAV: " + variant;
				return false;
			}

			const std::filesystem::path soundPath = CRuntimeAssetRoot::Resolve(variant);
			error_code assetError;

			// 판단 3-4. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
			if (soundPath.empty() || !std::filesystem::is_regular_file(soundPath, assetError) || assetError)
			{
				strOutStatus = "Esther action Sound variant is missing from Resources: " + variant;
				return false;
			}
		}

		staged.push_back(std::move(cue));
	}

	s_Cues = std::move(staged);
	s_iFixedTickHz = fixedTickHz;
	s_bLoaded = true;
	strOutStatus = "Loaded " + std::to_string(s_Cues.size()) + " Esther replicated action Sound cue(s).";

	return true;
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction
// handle 항목을 s_PlayingSoundHandles 끝에 추가해 수집한 순서를 보존한다.
bool_t CEstherActionSoundCueDocument::Play_Due(
	const ESTHER_ACTION_SOUND_OWNER_KIND eOwnerKind,
	const string& strOwnerId,
	const string& strActionId,
	const uint32_t iServerTick,
	const uint32_t iActionStartTick,
	ESTHER_ACTION_SOUND_PLAYBACK_STATE& State,
	string& strOutStatus)
{
	strOutStatus.clear();
	Update_SoundAudience();

	const bool_t isAudience = Is_EstherSoundAudience();

	if (!s_bLoaded || ESTHER_ACTION_SOUND_OWNER_KIND::END == eOwnerKind || !IsStableId(strOwnerId) ||
		!IsStableId(strActionId) || 0u == iServerTick || 0u == iActionStartTick || 0u == s_iFixedTickHz)
	{
		strOutStatus = "Esther action Sound runtime input is invalid or not loaded.";
		return false;
	}

	const uint32_t ageTicks = iServerTick - iActionStartTick;

	if (iServerTick != iActionStartTick && ageTicks > static_cast<uint32_t>((numeric_limits<int32_t>::max)()))
	{
		strOutStatus = "Esther action Sound start tick is in the future.";
		return false;
	}

	if (State.eOwnerKind != eOwnerKind || State.strOwnerId != strOwnerId || State.strActionId != strActionId ||
		State.iActionStartTick != iActionStartTick)
	{
		State.Reset();
		State.eOwnerKind = eOwnerKind;
		State.strOwnerId = strOwnerId;
		State.strActionId = strActionId;
		State.iActionStartTick = iActionStartTick;
	}

	const uint64_t ageMs = static_cast<uint64_t>(ageTicks) * 1000u / s_iFixedTickHz;
	size_t played = 0u;
	size_t dropped = 0u;

	// 판단 1. s_PlayingSoundHandles에 넣을 값은 s_Cues의 각 항목에서 가져온다.
	for (const ESTHER_ACTION_SOUND_CUE& cue : s_Cues)
	{
		if (cue.eOwnerKind != eOwnerKind || cue.strOwnerId != strOwnerId || cue.strActionId != strActionId ||
			State.AttemptedCueIds.end() != State.AttemptedCueIds.find(cue.strCueId) || ageMs < cue.iStartMs)
		{
			continue;
		}

		State.AttemptedCueIds.insert(cue.strCueId);

		if (!isAudience)
		{
			++dropped;
			continue;
		}

		if (ageMs > static_cast<uint64_t>(cue.iStartMs) + cue.iLateToleranceMs)
		{
			++dropped;
			continue;
		}

		const vector<string>& variants = CSoundCueCatalog::Find_Variants(cue.strCatalogOwnerId, cue.strSoundEvent);

		if (variants.empty())
		{
			++dropped;
			continue;
		}

		const size_t variantIndex =
			variants.size() == 1u
				? 0u
				: (static_cast<size_t>(iActionStartTick) + std::hash<string>{}(cue.strCueId)) % variants.size();
		const std::filesystem::path soundPath = CRuntimeAssetRoot::Resolve(variants[variantIndex]);
		error_code assetError;

		if (soundPath.empty() || !std::filesystem::is_regular_file(soundPath, assetError) || assetError)
		{
			++dropped;
			continue;
		}

		const uint64_t handle = CGameInstance::Get().Play_SoundCue(soundPath.wstring(), cue.fVolume);

		if (!handle)
		{
			++dropped;
			continue;
		}

		s_PlayingSoundHandles.push_back(handle);
		++played;
	}

	strOutStatus = "Esther action Sound occurrence played " + std::to_string(played) + ", dropped " +
				   std::to_string(dropped) + ".";

	return true;
}

// 대표 호출 위치 · CEstherActionSoundCueDocument::Play_Due
// 에스더 사운드의 청취 대상인지 확인한다. 더는 들을 수 없거나 이미 종료된 재생 핸들은 정지 처리 후 추적 목록에서 제거한다.
void CEstherActionSoundCueDocument::Update_SoundAudience()
{
	const bool_t isAudience = Is_EstherSoundAudience();
	auto& audio = CGameInstance::Get();

	// 판단 1. s_PlayingSoundHandles에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 iter에 이어 받는다.
	for (auto iter = s_PlayingSoundHandles.begin(); iter != s_PlayingSoundHandles.end();)
	{
		if (!isAudience || !audio.Is_SoundCueActive(*iter))
		{
			audio.Stop_SoundCue(*iter);
			iter = s_PlayingSoundHandles.erase(iter);
		}
		else
		{
			++iter;
		}
	}
}

// 호출 위치 · Loading_Boss.cpp의 CLoader::Ready_EstherSummonPresentation
// s_bLoaded 조건이 꺼진 경우 0을 반환한다. CRuntimeAssetRoot::Resolve에 assetId를 인자로 전달한다.
size_t CEstherActionSoundCueDocument::Preload_Sounds()
{
	if (!s_bLoaded)
	{
		return 0u;
	}

	set<string> assetIds;

	for (const ESTHER_ACTION_SOUND_CUE& cue : s_Cues)
	{
		for (const string& variant : CSoundCueCatalog::Find_Variants(cue.strCatalogOwnerId, cue.strSoundEvent))
		{
			assetIds.insert(variant);
		}
	}

	size_t loaded = 0u;

	// 판단 1. assetIds에는 개별 적용 대상이 들어 있다. Resolve 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const string& assetId : assetIds)
	{
		const std::filesystem::path soundPath = CRuntimeAssetRoot::Resolve(assetId);
		error_code assetError;
		uint32_t durationMs = 0u;

		if (!soundPath.empty() && std::filesystem::is_regular_file(soundPath, assetError) && !assetError &&
			CGameInstance::Get().Get_SoundDurationMs(soundPath.wstring(), durationMs))
		{
			++loaded;
		}
	}

	return loaded;
}
NS_END
