#include "KoukuCinematicAnimationCatalog.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"

// 호출 위치 · CKoukuCinematicAnimationCatalog::Parse
// 시네마틱 카탈로그에서 문자열 필드를 읽으며 없는 키나 다른 타입에는 빈 문자열을 반환한다.
static string Text(const DATA_JSON_VALUE& row, const char* name)
{
	const auto* value = row.Find(name);

	return value && value->Is_String() ? value->Get_String() : string{};
}
// 대표 호출 위치 · Unsigned
// 카탈로그의 숫자 필드를 찾아 유효한 수치만 출력 인수에 전달한다.
static bool Number(const DATA_JSON_VALUE& row, const char* name, double& number)
{
	const auto* value = row.Find(name);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
	{
		return false;
	}

	number = value->Get_Number();

	return true;
}
// 호출 위치 · CKoukuCinematicAnimationCatalog::Parse
// 카탈로그 숫자가 음이 아닌 정수이고 범위 안에 있는지 확인해 부호 없는 값으로 옮긴다.
static bool Unsigned(const DATA_JSON_VALUE& row, const char* name, uint32_t& number, const double max = 600000.0)
{
	double value = 0.0;

	if (!Number(row, name, value) || value < 0.0 || value > max || std::floor(value) != value)
	{
		return false;
	}

	number = static_cast<uint32_t>(value);

	return true;
}

NS_BEGIN(Client)
// 시네마틱 애니메이션 카탈로그 파일의 내용을 읽어 Parse에 넘긴다.
bool CKoukuCinematicAnimationCatalog::Load(vector<KOUKU_CINEMATIC_ANIMATION_GROUP>& groups, string& status)
{
	const auto path = CProjectDataRoot::Resolve(L"Animation/Reference/KoukuSaydon/KoukuSaydon.cinematicreference.json");
	error_code error;
	const auto bytes = std::filesystem::file_size(path, error);

	// 판단 1. 시네마틱 카탈로그는 8 MiB 이하인 파일만 읽는다. 파일 크기만큼 온전히 읽었을 때만 파싱해 읽기 실패가
	// 기존 카탈로그를 밀어내지 않게 한다.
	if (error || bytes > 8u * 1024u * 1024u)
	{
		status = "Cinematic reference is missing or exceeds 8 MiB; previous catalog preserved.";
		return false;
	}

	ifstream input(path, std::ios::binary);
	const string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

	if (!input || text.size() != bytes)
	{
		status = "Cinematic reference read failed; previous catalog preserved.";
		return false;
	}

	return Parse(text, groups, status);
}

// 호출 위치 · CKoukuCinematicAnimationCatalog::Load
// 카탈로그 문서의 동작·클립 식별자를 해석하고 잘못된 항목은 상태 메시지로 전달한다.
bool CKoukuCinematicAnimationCatalog::Parse(
	string_view text, vector<KOUKU_CINEMATIC_ANIMATION_GROUP>& groups, string& status)
{
	DATA_JSON_VALUE root;

	// 판단 1. Text도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, status))
	{
		return false;
	}

	uint32_t version = 0u;
	const auto* rows = root.Find("groups");

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 rows의 JSON 형식을 먼저 확인한다.
	if (Text(root, "schema") != "lostark.kouku-cinematic-animation-reference" ||
		Text(root, "authority") != "REFERENCE_ONLY" || !Unsigned(root, "formatVersion", version) || version != 1u ||
		!rows || !rows->Is_Array() || rows->Get_Array().size() > 128u)
	{
		status = "Invalid cinematic reference header; previous catalog preserved.";
		return false;
	}

	vector<KOUKU_CINEMATIC_ANIMATION_GROUP> staged;
	unordered_set<string> groupIds, keyIds;
	size_t keyCount = 0u, holdouts = 0u;

	// 판단 3. rows->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& row : rows->Get_Array())
	{
		KOUKU_CINEMATIC_ANIMATION_GROUP group;
		group.strId = Text(row, "id");
		group.strSceneId = Text(row, "sceneId");
		group.strDisplayName = Text(row, "displayName");
		group.strSourceScene = Text(row, "sourceScene");
		group.strGroupName = Text(row, "groupName");
		group.strProfileId = Text(row, "profileId");
		group.strRuntimeProfileId = Text(row, "runtimeProfileId");
		group.strModelAssetId = Text(row, "modelAssetId");
		group.strBindingStatus = Text(row, "bindingError");

		const auto* keys = row.Find("keys");

		// 판단 3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 keys의 JSON 형식을 먼저 확인한다.
		if (group.strId.empty() || !groupIds.insert(group.strId).second || group.strSceneId.empty() ||
			group.strDisplayName.empty() || !Unsigned(row, "matineeExport", group.iMatineeExport) ||
			!Unsigned(row, "groupExport", group.iGroupExport) || !keys || !keys->Is_Array() ||
			keys->Get_Array().size() > 256u)
		{
			status = "Invalid cinematic group; previous catalog preserved.";
			return false;
		}

		for (const auto& source : keys->Get_Array())
		{
			KOUKU_CINEMATIC_ANIMATION_KEY key;
			key.strId = Text(source, "id");
			key.strNotice = Text(source, "previewNotice");
			key.strSlot = Text(source, "slot");
			key.strStatus = Text(source, "error");

			const auto* native = source.Find("sourceKey");

			if (native && native->Is_Object())
			{
				key.strSourceClip = Text(*native, "animseqname");
				double seconds = 0.0;

				if (Number(*native, "animstartoffset", seconds))
				{
					key.fSourceInMs = seconds * 1000.0;
				}

				if (Number(*native, "animendoffset", seconds))
				{
					key.fSourceEndOffsetMs = seconds * 1000.0;
				}

				if (const auto* loop = native->Find("blooping"); loop && loop->Is_Boolean())
				{
					key.bSourceLoop = loop->Get_Boolean();
				}

				if (const auto* reverse = native->Find("breverse"); reverse && reverse->Is_Boolean())
				{
					key.bSourceReverse = reverse->Get_Boolean();
				}
			}

			if (key.strSourceClip.empty())
			{
				key.strStatus = "Missing native source key.";
			}

			auto& animation = key.Animation;
			animation.strProfileId = group.strRuntimeProfileId;
			animation.strSourceStageId = "RAW";
			animation.strSourceSlotId = key.strId;
			animation.strRuntimeClip = Text(source, "runtimeClip");
			animation.strEndPolicy = Text(source, "endPolicy");
			double rate = 0.0;

			if (key.strId.empty() || !keyIds.insert(group.strId + "/" + key.strId).second ||
				!Unsigned(source, "trackExport", key.iTrackExport) ||
				!Number(source, "nativeStartMs", key.fNativeStartMs) ||
				!Number(source, "localStartMs", key.fLocalStartMs) || key.fLocalStartMs < 0.0 ||
				!Unsigned(source, "sourceStartMs", animation.iSourceStartMs) ||
				!Unsigned(source, "sourceEndMs", animation.iSourceEndMs) ||
				!Unsigned(source, "playMs", animation.iPlayMs) || animation.iPlayMs == 0u ||
				!Number(source, "playRate", rate) || rate < .01 || rate > 16.0)
			{
				key.strStatus = "Invalid cinematic source key timing or identity.";
			}

			animation.fPlayRate = static_cast<float>(rate);

			if (key.strStatus.empty() &&
				(animation.strRuntimeClip.empty() || group.strProfileId.empty() ||
				 animation.iSourceEndMs <= animation.iSourceStartMs ||
				 (animation.strEndPolicy != "LOOP_TO_WINDOW" && animation.strEndPolicy != "HOLD_LAST_POSE")))
			{
				key.strStatus = "Cinematic key has no admitted forward source window.";
			}

			if (!key.strStatus.empty())
			{
				++holdouts;
			}

			group.Keys.push_back(std::move(key));
			++keyCount;
		}

		staged.push_back(std::move(group));
	}

	groups = std::move(staged);
	status = "Cinematic reference: " + std::to_string(groups.size()) + " actor groups / " + std::to_string(keyCount) +
			 " keys / " + std::to_string(holdouts) + " diagnostic keys.";

	return true;
}
NS_END
