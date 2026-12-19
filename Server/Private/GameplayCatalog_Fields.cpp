// 제품 설치 경로에서 읽은 bootstrap의 원문 해시와 기본 필드를 검증한다. 숫자 변환은 헤더의 동일한 템플릿을 쓴다.
#include "GameplayBootstrapFields.h"
#include "Server_Defines.h"
#include <Windows.h>
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(LostArk::Server::GameplayBootstrap)

// 주요 호출 · CGameplayCatalog::Build_NumericBalanceReceiptHashes(GameplayCatalog.cpp), CGameplayCatalog::Build_NumericBalanceSnapshot(GameplayCatalog.cpp)
bool Calculate_GameplayDataRevision(const string_view payload, LostArk::Shared::GameplayDataRevision& outRevision)
{
	if (payload.size() > (numeric_limits<ULONG>::max)())
	{
		return false;
	}

	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	DWORD hashObjectSize = 0u;
	DWORD bytesWritten = 0u;
	DWORD hashSize = 0u;
	vector<unsigned char> hashObject;
	LostArk::Shared::GameplayDataRevision revision{};
	bool succeeded = false;

	// 판단 1. SHA-256 공급자와 필요한 객체 크기를 먼저 확보한 뒤에만 해시 객체를 만든다. 초기화 실패를 빈 데이터의 정상 해시로 기록하지 않는다.
	if (0 <= BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_OBJECT_LENGTH,
				 reinterpret_cast<PUCHAR>(&hashObjectSize),
				 sizeof(hashObjectSize),
				 &bytesWritten,
				 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_HASH_LENGTH,
				 reinterpret_cast<PUCHAR>(&hashSize),
				 sizeof(hashSize),
				 &bytesWritten,
				 0u) &&
		hashSize == revision.Bytes.size())
	{
		hashObject.resize(hashObjectSize);

		if (0 <= BCryptCreateHash(algorithm, &hash, hashObject.data(), hashObjectSize, nullptr, 0u, 0u) &&
			0 <= BCryptHashData(
					 hash,
					 reinterpret_cast<PUCHAR>(const_cast<char*>(payload.data())),
					 static_cast<ULONG>(payload.size()),
					 0u) &&
			0 <= BCryptFinishHash(hash, revision.Bytes.data(), hashSize, 0u) && revision.Is_Valid())
		{
			succeeded = true;
		}
	}

	if (nullptr != hash)
	{
		BCryptDestroyHash(hash);
	}

	if (nullptr != algorithm)
	{
		BCryptCloseAlgorithmProvider(algorithm, 0u);
	}

	// 판단 2. SHA-256 계산이 끝날 때까지 결과는 지역 revision에 둔다. Windows 해시 호출이 실패해도 핸들을 정리하고 호출자의 이전 revision은 보존한다.
	if (succeeded)
	{
		outRevision = revision;
	}

	return succeeded;
}

// 호출 · CGameplayCatalog::Load(GameplayCatalog.cpp), CGameplayCatalog::Load_PublishedKoukuProduct(GameplayCatalog.cpp)
std::filesystem::path Resolve_DataRoot()
{
	wchar_t configured[32768]{};
	const DWORD configuredLength =
		GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", configured, static_cast<DWORD>(std::size(configured)));

	if (0u != configuredLength && configuredLength < std::size(configured))
	{
		return std::filesystem::path(configured).lexically_normal();
	}

	wchar_t modulePath[32768]{};
	const DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(std::size(modulePath)));

	if (0u == moduleLength || moduleLength >= std::size(modulePath))
	{
		return {};
	}

	return std::filesystem::path(modulePath).parent_path().parent_path() / L"DataFiles";
}

// 주요 호출 · CGameplayCatalog::Build_NumericBalanceReceiptHashes(GameplayCatalog.cpp), CGameplayCatalog::Build_NumericBalanceSnapshot(GameplayCatalog.cpp)
vector<string_view> SplitTabs(const string& line)
{
	vector<string_view> fields;
	const string_view view(line);
	size_t start = 0;

	while (true)
	{
		const size_t tab = view.find('\t', start);
		fields.push_back(view.substr(start, string_view::npos == tab ? tab : tab - start));

		if (string_view::npos == tab)
		{
			break;
		}

		start = tab + 1;
	}

	return fields;
}

// 주요 호출 · CGameplayCatalog::Build_NumericBalanceReceiptHashes(GameplayCatalog.cpp), CGameplayCatalog::Build_NumericBalanceSnapshot(GameplayCatalog.cpp)
void StripCarriageReturn(string& line)
{
	if (!line.empty() && '\r' == line.back())
	{
		line.pop_back();
	}
}

static bool Is_Value(const unsigned char character)
{
	return 0 != std::isalnum(character) || character == '_' || character == '-' || character == '.';
}

// 주요 호출 · CGameplayCatalog::Build_KoukuRaidFlowPreview(GameplayCatalog.cpp), CGameplayCatalog::Build_ValtanBattlePreview(GameplayCatalog.cpp)
bool IsStableId(const string_view value)
{

	return !value.empty() && value.size() <= 128u && std::all_of(value.begin(), value.end(), Is_Value);
}

// 호출 · CGameplayCatalog::Parse_BootstrapSkillRow(GameplayCatalog.cpp)
bool ParseSkillKind(const string_view value, LostArk::Shared::PLAYER_SKILL_KIND& output)
{
	using LostArk::Shared::PLAYER_SKILL_KIND;

	// 판단 1. 기술 행이 지정한 종류를 대응하는 서버 enum으로 변환한다. 등록되지 않은 문자열을 일반 액티브 기술로 간주하면 발동 규칙이 달라지므로 승인하지 않는다.
	if ("ACTIVE" == value)
	{
		output = PLAYER_SKILL_KIND::ACTIVE;
	}
	else if ("COMBO" == value)
	{
		output = PLAYER_SKILL_KIND::COMBO;
	}
	else if ("HOLD" == value)
	{
		output = PLAYER_SKILL_KIND::HOLD;
	}
	else if ("COUNTER" == value)
	{
		output = PLAYER_SKILL_KIND::COUNTER;
	}
	else if ("STANDUP" == value)
	{
		output = PLAYER_SKILL_KIND::STANDUP;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp), CGameplayCatalog::Parse_BootstrapSkillRow(GameplayCatalog.cpp)
bool ParseCharacterClass(const string_view value, LostArk::Shared::CHARACTER_CLASS_ID& output)
{
	using LostArk::Shared::CHARACTER_CLASS_ID;

	// 판단 1. 게시 데이터의 직업 이름을 통신에서 공유하는 직업 종류로 해석한다. 앞뒤 순번에 의지하지 않아 게시 순서가 바뀌어도 같은 직업이 된다.
	if ("LANCE_MASTER" == value)
	{
		output = CHARACTER_CLASS_ID::LANCE_MASTER;
	}
	else if ("GUNSLINGER" == value)
	{
		output = CHARACTER_CLASS_ID::GUNSLINGER;
	}
	else if ("SLAYER" == value)
	{
		output = CHARACTER_CLASS_ID::SLAYER;
	}
	else if ("ARTIST" == value)
	{
		output = CHARACTER_CLASS_ID::ARTIST;
	}
	else if ("DIMENSIONMASTER" == value)
	{
		output = CHARACTER_CLASS_ID::DIMENSIONMASTER;
	}
	else if ("WARLORD" == value)
	{
		output = CHARACTER_CLASS_ID::WARLORD;
	}
	else if ("GUARDIANKNIGHT" == value)
	{
		output = CHARACTER_CLASS_ID::GUARDIANKNIGHT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp), CGameplayCatalog::Parse_BootstrapSkillRow(GameplayCatalog.cpp)
bool ParseStance(const string_view value, LostArk::Shared::PLAYER_STANCE_ID& output)
{
	using LostArk::Shared::PLAYER_STANCE_ID;

	// 판단 1. 자세 미지정도 유효한 스킬 설정이다. 자세 전환을 요구하지 않는 경우와 특정 직업 자세를 요구하는 경우를 별도 값으로 구분한다.
	if ("NONE" == value)
	{
		output = PLAYER_STANCE_ID::NONE;
	}
	else if ("LANCE_MASTER_LONG_SPEAR" == value)
	{
		output = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
	}
	else if ("LANCE_MASTER_SHORT_SPEAR" == value)
	{
		output = PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR;
	}
	else if ("WARLORD_NORMAL" == value)
	{
		output = PLAYER_STANCE_ID::WARLORD_NORMAL;
	}
	else if ("WARLORD_DEFENSE" == value)
	{
		output = PLAYER_STANCE_ID::WARLORD_DEFENSE;
	}
	else if ("GUARDIANKNIGHT_HUMAN" == value)
	{
		output = PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN;
	}
	else if ("GUARDIANKNIGHT_DRAGON" == value)
	{
		output = PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON;
	}
	else
	{
		return false;
	}

	return true;
}

NS_END
