#include "EffectV2_Catalog.h"
#include "Client_StdDefines.h"
#include "ProjectDataRoot.h"
#include "EffectV2_Runtime.h"
#include "DataJson.h"
#include <bcrypt.h>
#include <cctype>
#include <cstdio>

#pragma comment(lib, "bcrypt.lib")

static constexpr const char* BOSS_VALTAN_ARCHETYPE_ID = "BOSS_VALTAN";
static constexpr string_view DOCUMENT_SUFFIX = ".effectv2.json";
static constexpr string_view GROUP_SUFFIX = ".effectv2group.json";
static constexpr uint32_t MAX_BINDING_MS = 600000u;
static constexpr const char* READ_SET_SCHEMA = "lostark.effect-v2-binding-read-set";

// 호출 위치 · CEffectV2Catalog::Prepare_BossValtanBindingDraftSave
// Client::EFFECT_V2_RESOURCE_KIND::GROUP 값이 eKind와 같은 경우 "GROUP"를 선택하고 그 밖에는 "LEAF"를 반환한다.
static const char* Resource_KindKey(const Client::EFFECT_V2_RESOURCE_KIND eKind)
{
	return Client::EFFECT_V2_RESOURCE_KIND::GROUP == eKind ? "GROUP" : "LEAF";
}

// 대표 호출 위치 · CEffectV2Catalog::Read_Inventory
// strMessage의 값을 출력 참조 strOutError로 옮긴다.
static bool_t Fail(string& strOutError, string strMessage)
{
	strOutError = std::move(strMessage);
	return false;
}

// 대표 호출 위치 · Stage_Groups
// strMessage 항목을 Diagnostics 끝에 추가해 수집한 순서를 보존한다.
static void Diagnose(vector<string>& Diagnostics, string strMessage)
{
	Diagnostics.push_back(std::move(strMessage));
}

// 대표 호출 위치 · CEffectV2Catalog::Read_Inventory (strOutError에 Row.strStatus 전달)
// Path 경로를 바이너리 스트림 Stream으로 열어 읽는다.
static bool_t Read_TextFile(const std::filesystem::path& Path, string& strOutText, string& strOutError)
{
	ifstream Stream(Path, std::ios::binary);

	if (!Stream)
	{
		return Fail(strOutError, "Cannot open: " + Path.string());
	}

	strOutText.assign(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());

	if (!Stream.good() && !Stream.eof())
	{
		return Fail(strOutError, "Cannot read: " + Path.string());
	}

	return true;
}

// 대표 호출 위치 · Stage_Groups (strOutDigest에 Row.strSha256 전달)
static bool_t Calculate_Sha256LowerHex(const string_view Payload, string& strOutDigest)
{
	// 판단 1. 입력 바이트의 SHA-256을 Windows 암호화 API로 구해 소문자 16진수 문자열로 반환한다. API 입력 길이를 넘거나 해시 계산에 실패하면 false다.
	if (Payload.size() > (numeric_limits<ULONG>::max)())
	{
		return false;
	}

	BCRYPT_ALG_HANDLE hAlgorithm = nullptr;
	BCRYPT_HASH_HANDLE hHash = nullptr;
	DWORD iHashObjectSize = 0u;
	DWORD iBytesWritten = 0u;
	DWORD iHashSize = 0u;
	vector<unsigned char> HashObject;
	vector<unsigned char> Digest;
	bool_t bSucceeded = false;

	// 판단 1-1. SHA-256 공급자를 연 뒤 내부 상태 버퍼와 다이제스트 길이를 질의한다.
	// 두 크기를 얻은 경우에만 버퍼를 할당하고 해시 생성에 들어간다.
	if (0 <= BCryptOpenAlgorithmProvider(&hAlgorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) &&
		0 <= BCryptGetProperty(
				 hAlgorithm,
				 BCRYPT_OBJECT_LENGTH,
				 reinterpret_cast<PUCHAR>(&iHashObjectSize),
				 sizeof(iHashObjectSize),
				 &iBytesWritten,
				 0u) &&
		0 <= BCryptGetProperty(
				 hAlgorithm,
				 BCRYPT_HASH_LENGTH,
				 reinterpret_cast<PUCHAR>(&iHashSize),
				 sizeof(iHashSize),
				 &iBytesWritten,
				 0u))
	{
		HashObject.resize(iHashObjectSize);
		Digest.resize(iHashSize);

		// 판단 1-2. BCrypt 해시 객체를 만든 뒤 실제 페이로드 입력과 최종화를 차례로 수행한다.
		// 세 단계가 모두 성공한 경우에만 결과 바이트를 16진 문자열로 내보낸다.
		if (0 <= BCryptCreateHash(hAlgorithm, &hHash, HashObject.data(), iHashObjectSize, nullptr, 0u, 0u) &&
			0 <= BCryptHashData(
					 hHash,
					 reinterpret_cast<PUCHAR>(const_cast<char*>(Payload.data())),
					 static_cast<ULONG>(Payload.size()),
					 0u) &&
			0 <= BCryptFinishHash(hHash, Digest.data(), iHashSize, 0u))
		{
			constexpr char HEX[] = "0123456789abcdef";
			strOutDigest.resize(Digest.size() * 2u);

			for (size_t iIndex = 0u; iIndex < Digest.size(); ++iIndex)
			{
				strOutDigest[iIndex * 2u] = HEX[Digest[iIndex] >> 4u];
				strOutDigest[iIndex * 2u + 1u] = HEX[Digest[iIndex] & 0x0fu];
			}

			bSucceeded = true;
		}
	}

	if (nullptr != hHash)
	{
		BCryptDestroyHash(hHash);
	}

	if (nullptr != hAlgorithm)
	{
		BCryptCloseAlgorithmProvider(hAlgorithm, 0u);
	}

	return bSucceeded;
}

// 대표 호출 위치 · CEffectV2Catalog::Read_Inventory
// OutIds 항목을 정렬해 후속 작업에 넘긴다.
static bool_t Enumerate_StableIds(
	const std::filesystem::path& Directory,
	const string_view Suffix,
	vector<string>& OutIds,
	vector<string>& Diagnostics,
	string& strOutError)
{
	OutIds.clear();
	error_code Error;

	if (Directory.empty() || !std::filesystem::is_directory(Directory, Error) || Error)
	{
		return Fail(strOutError, "Effect V2 catalog directory is unavailable: " + Directory.string());
	}

	std::filesystem::directory_iterator Iterator(Directory, std::filesystem::directory_options::none, Error);

	if (Error)
	{
		return Fail(strOutError, "Effect V2 catalog directory could not be opened: " + Directory.string());
	}

	const std::filesystem::directory_iterator End;

	for (; Iterator != End; Iterator.increment(Error))
	{
		if (Error)
		{
			return Fail(strOutError, "Effect V2 catalog directory enumeration failed: " + Directory.string());
		}

		const std::filesystem::directory_entry& Entry = *Iterator;
		const string strFileName = Entry.path().filename().string();

		if (!strFileName.ends_with(Suffix))
		{
			continue;
		}

		const std::filesystem::file_status Status = Entry.symlink_status(Error);

		if (Error || !std::filesystem::is_regular_file(Status))
		{
			Diagnose(Diagnostics, "Skipped non-regular Effect V2 source: " + Entry.path().string());
			Error.clear();
			continue;
		}

		const string strId = strFileName.substr(0u, strFileName.size() - Suffix.size());

		if (strId.empty() || strId.size() > (Suffix == GROUP_SUFFIX ? 160u : 80u) ||
			!std::all_of(
				strId.begin(),
				strId.end(),
				[](const unsigned char Character)
				{
					return (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') ||
						   (Character >= '0' && Character <= '9') || Character == '.' || Character == '_' ||
						   Character == '-';
				}))
		{
			Diagnose(Diagnostics, "Skipped Effect V2 source with invalid stable ID: " + strFileName);
			continue;
		}

		OutIds.push_back(strId);
	}

	if (Error)
	{
		return Fail(strOutError, "Effect V2 catalog directory enumeration failed: " + Directory.string());
	}

	std::sort(OutIds.begin(), OutIds.end());

	const auto Duplicate = std::adjacent_find(OutIds.begin(), OutIds.end());

	// 판단 1. 파일 목록에서 같은 안정 ID가 발견되면 진단을 남기고 한 번만 반환한다. 이어서 문서를 여는 단계에 중복된 작업을 넘기지 않는다.
	if (Duplicate != OutIds.end())
	{
		Diagnose(Diagnostics, "Skipped duplicate Effect V2 stable IDs in: " + Directory.string());
		OutIds.erase(std::unique(OutIds.begin(), OutIds.end()), OutIds.end());
	}

	return true;
}

// 대표 호출 위치 · CEffectV2Catalog::Reload_BossValtan
// Staged의 값을 출력 참조 OutDocuments로 옮긴다.
static bool_t Stage_Documents(
	vector<Client::EFFECT_V2_DOCUMENT>& OutDocuments,
	vector<string>& Diagnostics,
	string& strOutError,
	vector<Client::EFFECT_V2_RESOURCE_READ_ROW>* const pOutReadRows = nullptr)
{
	// 판단 1. pOutReadRows의 참조를 얻은 경우에만 멤버 clear에 접근한다.
	if (nullptr != pOutReadRows)
	{
		pOutReadRows->clear();
	}

	vector<string> Ids;

	if (!Enumerate_StableIds(
			Client::CEffectV2Document::Document_Directory(),
			DOCUMENT_SUFFIX,
			Ids,
			Diagnostics,
			strOutError))
	{
		return false;
	}

	vector<Client::EFFECT_V2_DOCUMENT> Staged;
	Staged.reserve(Ids.size());

	// 판단 2. Staged에 넣을 값은 Ids의 각 항목에서 가져온다.
	for (const string& strEffectId : Ids)
	{
		const std::filesystem::path Path = Client::CEffectV2Document::Document_Path(strEffectId);
		string strSourceBytes;
		Client::EFFECT_V2_DOCUMENT Document;

		// 판단 2-1. Calculate_Sha256LowerHex도 strSourceBytes를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Read_TextFile(Path, strSourceBytes, strOutError) ||
			!Client::CEffectV2Document::Parse_Document(strSourceBytes, Document, strOutError) ||
			Document.strEffectId != strEffectId)
		{
			if (Document.strEffectId != strEffectId && strOutError.empty())
			{
				strOutError = "effectId does not match the file name.";
			}

			Diagnose(Diagnostics, "Skipped Effect V2 document '" + strEffectId + "': " + strOutError);
			strOutError.clear();
			continue;
		}

		// 판단 2-2. pOutReadRows의 참조를 얻은 경우에만 멤버 push_back에 접근한다.
		if (nullptr != pOutReadRows)
		{
			Client::EFFECT_V2_RESOURCE_READ_ROW Row;
			Row.eKind = Client::EFFECT_V2_RESOURCE_KIND::LEAF;
			Row.strResourceId = strEffectId;
			Row.strRepositoryPath = "Data/Effects/V2/Authored/" + strEffectId + string(DOCUMENT_SUFFIX);

			if (!Calculate_Sha256LowerHex(strSourceBytes, Row.strSha256))
			{
				return Fail(strOutError, "Could not hash Effect V2 document at catalog Reload: " + Path.string());
			}

			pOutReadRows->push_back(std::move(Row));
		}

		Staged.push_back(std::move(Document));
	}

	OutDocuments = std::move(Staged);

	return true;
}

// 대표 호출 위치 · CEffectV2Catalog::Reload_BossValtan
// Staged의 값을 출력 참조 OutGroups로 옮긴다.
static bool_t Stage_Groups(
	vector<Client::EFFECT_V2_GROUP>& OutGroups,
	vector<string>& Diagnostics,
	string& strOutError,
	vector<Client::EFFECT_V2_RESOURCE_READ_ROW>* const pOutReadRows = nullptr)
{
	// 판단 1. pOutReadRows의 참조를 얻은 경우에만 멤버 clear에 접근한다.
	if (nullptr != pOutReadRows)
	{
		pOutReadRows->clear();
	}

	vector<string> Ids;

	if (!Enumerate_StableIds(Client::CEffectV2Document::Group_Directory(), GROUP_SUFFIX, Ids, Diagnostics, strOutError))
	{
		return false;
	}

	vector<Client::EFFECT_V2_GROUP> Staged;
	Staged.reserve(Ids.size());

	// 판단 2. Staged에 넣을 값은 Ids의 각 항목에서 가져온다.
	for (const string& strGroupId : Ids)
	{
		const std::filesystem::path Path = Client::CEffectV2Document::Group_Path(strGroupId);
		string strSourceBytes;
		Client::EFFECT_V2_GROUP Group;

		// 판단 2-1. Calculate_Sha256LowerHex도 strSourceBytes를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Read_TextFile(Path, strSourceBytes, strOutError) ||
			!Client::CEffectV2Document::Parse_Group(strSourceBytes, Group, strOutError) ||
			Group.strGroupId != strGroupId)
		{
			if (Group.strGroupId != strGroupId && strOutError.empty())
			{
				strOutError = "groupId does not match the file name.";
			}

			Diagnose(Diagnostics, "Skipped Effect V2 group '" + strGroupId + "': " + strOutError);
			strOutError.clear();
			continue;
		}

		// 판단 2-2. pOutReadRows의 참조를 얻은 경우에만 멤버 push_back에 접근한다.
		if (nullptr != pOutReadRows)
		{
			Client::EFFECT_V2_RESOURCE_READ_ROW Row;
			Row.eKind = Client::EFFECT_V2_RESOURCE_KIND::GROUP;
			Row.strResourceId = strGroupId;
			Row.strRepositoryPath = "Data/Effects/V2/Groups/" + strGroupId + string(GROUP_SUFFIX);

			if (!Calculate_Sha256LowerHex(strSourceBytes, Row.strSha256))
			{
				return Fail(strOutError, "Could not hash Effect V2 group at catalog Reload: " + Path.string());
			}

			pOutReadRows->push_back(std::move(Row));
		}

		Staged.push_back(std::move(Group));
	}

	OutGroups = std::move(Staged);

	return true;
}

// 대표 호출 위치 · CEffectV2Catalog::Reload_BossValtan
// Staged의 값을 출력 참조 OutBindings로 옮긴다.
static bool_t Stage_BossValtanBindings(
	vector<Client::EFFECT_V2_BINDING>& OutBindings,
	bool_t& bOutComplete,
	vector<string>& Diagnostics,
	string& strOutError,
	string* const pOutSourceBytes = nullptr)
{
	OutBindings.clear();
	bOutComplete = false;
	(void)Diagnostics;

	// 판단 1. pOutSourceBytes의 참조를 얻은 경우에만 멤버 clear에 접근한다.
	if (nullptr != pOutSourceBytes)
	{
		pOutSourceBytes->clear();
	}

	const std::filesystem::path Path = Client::CEffectV2Document::Binding_Path(BOSS_VALTAN_ARCHETYPE_ID);
	string strText;

	// 판단 2. Client::CEffectV2Document::Parse_Bindings도 strText를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Read_TextFile(Path, strText, strOutError))
	{
		strOutError = "BOSS_VALTAN strict formatVersion 2 binding read failed before "
					  "snapshot commit: " +
					  strOutError;
		return false;
	}

	vector<Client::EFFECT_V2_BINDING> Staged;

	if (!Client::CEffectV2Document::Parse_Bindings(strText, BOSS_VALTAN_ARCHETYPE_ID, Staged, strOutError))
	{
		strOutError = "BOSS_VALTAN strict formatVersion 2 binding parse failed before "
					  "snapshot commit: " +
					  strOutError;
		return false;
	}

	OutBindings = std::move(Staged);
	bOutComplete = true;

	if (nullptr != pOutSourceBytes)
	{
		*pOutSourceBytes = std::move(strText);
	}

	return true;
}

// 대표 호출 위치 · Cross_Validate
// strId가 비어 있는 경우 또는 strId.size() 값이 iMaximumLength 초과인 경우 false를 반환한다. strId의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool_t Is_StableAsciiId(const string_view strId, const size_t iMaximumLength = 160u)
{
	if (strId.empty() || strId.size() > iMaximumLength)
	{
		return false;
	}

	return std::all_of(
		strId.begin(),
		strId.end(),
		[](const char Value)
		{
			const unsigned char Character = static_cast<unsigned char>(Value);

			return 0 != std::isalnum(Character) || '.' == Value || '_' == Value || '-' == Value;
		});
}

// 호출 위치 · Cross_Validate (Transform에 Binding.LocalTransform 전달)
// Transform.vTranslation.x, Transform.vTranslation.y, Transform.vTranslation.z, Transform.vRotation.x 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t Is_ValidLocalTransform(const Client::EFFECT_V2_LOCAL_TRANSFORM& Transform)
{
	return std::isfinite(Transform.vTranslation.x) && std::isfinite(Transform.vTranslation.y) &&
		   std::isfinite(Transform.vTranslation.z) && std::isfinite(Transform.vRotation.x) &&
		   std::isfinite(Transform.vRotation.y) && std::isfinite(Transform.vRotation.z) &&
		   std::isfinite(Transform.vScale.x) && std::isfinite(Transform.vScale.y) &&
		   std::isfinite(Transform.vScale.z) && Transform.vScale.x > 0.f && Transform.vScale.y > 0.f &&
		   Transform.vScale.z > 0.f;
}

// 호출 위치 · Generate_StableBindingId
// Bindings에서 strBindingId 값이 strBindingId와 일치하는 항목을 찾는다.
static bool_t Contains_BindingId(const vector<Client::EFFECT_V2_BINDING>& Bindings, const string_view strBindingId)
{
	return Bindings.end() != std::find_if(
								 Bindings.begin(),
								 Bindings.end(),
								 [strBindingId](const Client::EFFECT_V2_BINDING& Binding)
								 {
									 return Binding.strBindingId == strBindingId;
								 });
}

// 새 배치에만 이름을 발급한다. 이미 저장된 배치의 이동과 시간 변경은 ID에 영향을 주지 않는다.
static string Generate_StableBindingId(
	const vector<Client::EFFECT_V2_BINDING>& Bindings, const Client::EFFECT_V2_BINDING& Binding)
{
	const string& strResource = !Binding.strResourceId.empty()
									? Binding.strResourceId
									: (Binding.strGroupId.empty() ? Binding.strEffectId : Binding.strGroupId);

	// 판단 1. 각 부분은 reader에서 허용하는 ASCII 식별자다. 접미사까지 160자 이내로 둔다.
	const string strBase = "binding.valtan.authored." + Binding.strPatternId.substr(0, 48) + "." +
						   Binding.strStageId.substr(0, 32) + "." + strResource.substr(0, 46);

	for (uint32_t iNumber = 1u; iNumber <= Bindings.size() + 1u; ++iNumber)
	{
		const string strCandidate = strBase + "." + std::to_string(iNumber);

		if (!Contains_BindingId(Bindings, strCandidate))
		{
			return strCandidate;
		}
	}

	return {};
}

// 대표 호출 위치 · CEffectV2Catalog::Commit_BossValtanBindingsLocked (Bindings에 pCandidate->m_BossValtanBindings 전달)
// 문서·그룹·바인딩을 ID별로 대조해 서로 참조하는 리소스가 실제로 존재하는지 검증한다.
static bool_t Cross_Validate(
	const vector<Client::EFFECT_V2_DOCUMENT>& Documents,
	const vector<Client::EFFECT_V2_GROUP>& Groups,
	const vector<Client::EFFECT_V2_BINDING>& Bindings,
	string& strOutError)
{
	map<string, const Client::EFFECT_V2_DOCUMENT*, std::less<>> DocumentsById;

	// 판단 1. 문서 ID를 먼저 색인하고 그룹이 같은 이름을 재사용하는지도 검사한다. 결합 데이터가 같은 ID를 문서와 그룹 중 어느 쪽으로 찾아야 하는지 모호해지는 것을 막는다.
	for (const Client::EFFECT_V2_DOCUMENT& Document : Documents)
	{
		if (!DocumentsById.emplace(Document.strEffectId, &Document).second)
		{
			return Fail(strOutError, "Effect V2 catalog has duplicate effectId: " + Document.strEffectId);
		}
	}

	map<string, const Client::EFFECT_V2_GROUP*, std::less<>> GroupsById;

	for (const Client::EFFECT_V2_GROUP& Group : Groups)
	{
		if (DocumentsById.contains(Group.strGroupId))
		{
			return Fail(strOutError, "Effect V2 groupId collides with an authored effect: " + Group.strGroupId);
		}

		if (!GroupsById.emplace(Group.strGroupId, &Group).second)
		{
			return Fail(strOutError, "Effect V2 catalog has duplicate groupId: " + Group.strGroupId);
		}

		for (const Client::EFFECT_V2_GROUP_CHILD& Child : Group.Children)
		{
			if (Client::EFFECT_V2_RESOURCE_KIND::GROUP == Child.eResourceKind)
			{
				return Fail(
					strOutError,
					"Nested Effect V2 groups are not supported by the current "
					"runtime: " +
						Group.strGroupId + " -> " + Child.strResourceId);
			}

			if (Client::EFFECT_V2_RESOURCE_KIND::LEAF != Child.eResourceKind ||
				!DocumentsById.contains(Child.strResourceId))
			{
				return Fail(
					strOutError,
					"Effect V2 group child has no authored leaf document: " + Group.strGroupId + " -> " +
						Child.strResourceId);
			}
		}
	}

	map<string, bool_t, std::less<>> BindingIds;

	// 판단 2. 바인딩에 적힌 종류에 맞춰 실제 문서 또는 그룹을 조회한다. 구조가 올바르더라도 참조 대상이 빠진 카탈로그는 게임에 넘기지 않는다.
	for (const Client::EFFECT_V2_BINDING& Binding : Bindings)
	{
		if (!Is_StableAsciiId(Binding.strBindingId) || !BindingIds.emplace(Binding.strBindingId, true).second)
		{
			return Fail(strOutError, "BOSS_VALTAN Effect V2 binding requires one unique stable bindingId.");
		}

		if ((Client::EFFECT_V2_RESOURCE_KIND::LEAF != Binding.eResourceKind &&
			 Client::EFFECT_V2_RESOURCE_KIND::GROUP != Binding.eResourceKind) ||
			!Is_StableAsciiId(
				Binding.strResourceId,
				Client::EFFECT_V2_RESOURCE_KIND::LEAF == Binding.eResourceKind ? 80u : 160u))
		{
			return Fail(strOutError, "BOSS_VALTAN Effect V2 binding has an invalid typed resource.");
		}

		if (!Is_StableAsciiId(Binding.strPatternId) || !Is_StableAsciiId(Binding.strStageId) ||
			!Is_StableAsciiId(Binding.strActionId))
		{
			return Fail(strOutError, "BOSS_VALTAN Effect V2 binding has an invalid typed pattern/stage/action scope.");
		}

		// 판단 2-1. 스테이지 시계와 클립 발생 시계는 반복 기준이 다르다.
		// 시작 시간 상한·반복 방식과 클립 ID 유무를 함께 대조해 시각을 해석할 수 없는 바인딩을 거절한다.
		if (Binding.iStartMs > MAX_BINDING_MS ||
			(Client::EFFECT_V2_CLOCK_BASIS::STAGE != Binding.eClockBasis &&
			 Client::EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE != Binding.eClockBasis) ||
			(Client::EFFECT_V2_REPEAT_POLICY::ONCE != Binding.eRepeatPolicy &&
			 Client::EFFECT_V2_REPEAT_POLICY::EACH_LOOP != Binding.eRepeatPolicy) ||
			(Client::EFFECT_V2_CLOCK_BASIS::STAGE == Binding.eClockBasis &&
			 (!Binding.strClipOccurrenceId.empty() ||
			  Client::EFFECT_V2_REPEAT_POLICY::ONCE != Binding.eRepeatPolicy)) ||
			(Client::EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE == Binding.eClockBasis &&
			 !Is_StableAsciiId(Binding.strClipOccurrenceId)))
		{
			return Fail(strOutError, "BOSS_VALTAN Effect V2 binding has an invalid typed clock.");
		}

		// 판단 2-2. 앵커 슬롯이 유효하고 따라가기/시작점 고정과 회전 기준이 지원되어야 한다.
		// 로컬 변환값까지 유효한 경우에만 발탄 큐의 좌표계를 구성한다.
		if (!Is_StableAsciiId(Binding.strAnchorSlotId) ||
			(Client::EFFECT_V2_FOLLOW_POLICY::FOLLOW_SLOT != Binding.eFollowPolicy &&
			 Client::EFFECT_V2_FOLLOW_POLICY::SNAPSHOT_AT_START != Binding.eFollowPolicy) ||
			(Client::EFFECT_V2_ROTATION_BASIS::SLOT != Binding.eRotationBasis &&
			 Client::EFFECT_V2_ROTATION_BASIS::TARGET_YAW != Binding.eRotationBasis &&
			 Client::EFFECT_V2_ROTATION_BASIS::WORLD != Binding.eRotationBasis) ||
			!Is_ValidLocalTransform(Binding.LocalTransform))
		{
			return Fail(strOutError, "BOSS_VALTAN Effect V2 binding has an invalid typed anchor.");
		}

		// 판단 2-3. 자연 종료·스테이지 끝·클립 발생 끝·명시 종료 중 지원하는 정책을 확인한다.
		// 클립 끝을 쓰려면 실제로 클립 발생 시계를 사용해야 종료 경계를 찾을 수 있다.
		if ((Client::EFFECT_V2_STOP_POLICY::NATURAL != Binding.eStopPolicy &&
			 Client::EFFECT_V2_STOP_POLICY::STAGE_END != Binding.eStopPolicy &&
			 Client::EFFECT_V2_STOP_POLICY::CLIP_OCCURRENCE_END != Binding.eStopPolicy &&
			 Client::EFFECT_V2_STOP_POLICY::EXPLICIT != Binding.eStopPolicy) ||
			(Client::EFFECT_V2_STOP_POLICY::CLIP_OCCURRENCE_END == Binding.eStopPolicy &&
			 Client::EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE != Binding.eClockBasis))
		{
			return Fail(strOutError, "BOSS_VALTAN Effect V2 binding has an invalid typed stopPolicy.");
		}

		if (Client::EFFECT_V2_RESOURCE_KIND::LEAF == Binding.eResourceKind)
		{
			if (!DocumentsById.contains(Binding.strResourceId))
			{
				return Fail(
					strOutError,
					"BOSS_VALTAN Effect V2 binding has no authored document: " + Binding.strResourceId);
			}
		}
		else if (!GroupsById.contains(Binding.strResourceId))
		{
			return Fail(strOutError, "BOSS_VALTAN Effect V2 binding has no group document: " + Binding.strResourceId);
		}
	}

	return true;
}

// 호출 위치 · CEffectV2Catalog::Commit_BossValtanBindingsLocked (Right에 m_pSnapshot->m_Documents 전달)
// Left.size() 값이 Right.size()와 다른 경우 false를 반환한다. Left에 size를 전달한다.
static bool_t Matches_DocumentBaseline(
	const vector<Client::EFFECT_V2_DOCUMENT>& Left, const vector<Client::EFFECT_V2_DOCUMENT>& Right)
{
	if (Left.size() != Right.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t iIndex = 0u; iIndex < Left.size(); ++iIndex)
	{
		if (Client::CEffectV2Document::Serialize_Document(Left[iIndex]) !=
			Client::CEffectV2Document::Serialize_Document(Right[iIndex]))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CEffectV2Catalog::Commit_BossValtanBindingsLocked (Right에 m_pSnapshot->m_Groups 전달)
// Left.size() 값이 Right.size()와 다른 경우 false를 반환한다. Left에 size를 전달한다.
static bool_t Matches_GroupBaseline(
	const vector<Client::EFFECT_V2_GROUP>& Left, const vector<Client::EFFECT_V2_GROUP>& Right)
{
	if (Left.size() != Right.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t iIndex = 0u; iIndex < Left.size(); ++iIndex)
	{
		if (Client::CEffectV2Document::Serialize_Group(Left[iIndex]) !=
			Client::CEffectV2Document::Serialize_Group(Right[iIndex]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CEffectV2Catalog::Stage_MoveBossValtanBinding
// 단계 바인딩의 안정 ASCII ID와 식별 필드를 검사해 다른 바인딩에 잘못 적용되는 요청을 거부한다.
static bool_t Validate_StageBindingIdentity(const Client::EFFECT_V2_STAGE_BINDING_KEY& Key, string& strOutError)
{
	if (!Is_StableAsciiId(Key.strBindingId))
	{
		return Fail(strOutError, "Effect V2 mutation requires one stable formatVersion 2 bindingId.");
	}

	return true;
}

// 대표 호출 위치 · CEffectV2Catalog::Stage_MoveBossValtanBinding
static bool_t Validate_StageBindingAppendRequest(const Client::EFFECT_V2_STAGE_BINDING_KEY& Key, string& strOutError)
{
	if (!Is_StableAsciiId(Key.strResourceId, Key.bGroup ? 160u : 80u))
	{
		return Fail(strOutError, "Effect V2 append rejected an invalid stable resource ID.");
	}

	// 판단 1. 그룹·단일 리소스 종류별 길이 규칙과 ID를 확인한 뒤 단계에 바인딩을 추가할 수 있는지 판정한다.
	if (!Is_StableAsciiId(Key.strPatternId) || !Is_StableAsciiId(Key.strStageId) || !Is_StableAsciiId(Key.strActionId))
	{
		return Fail(strOutError, "Effect V2 append requires stable patternId, stageId and actionId scope fields.");
	}

	if (Key.iStartMs > MAX_BINDING_MS)
	{
		return Fail(strOutError, "Effect V2 append startMs exceeds the ten-minute authoring limit.");
	}

	return true;
}

// 호출 위치 · Resolve_UniqueStageBindingIndex
// Binding.strBindingId 값이 Key.strBindingId와 같은지 확인한다.
static bool_t Matches_StageBindingKey(
	const Client::EFFECT_V2_BINDING& Binding, const Client::EFFECT_V2_STAGE_BINDING_KEY& Key)
{
	return Binding.strBindingId == Key.strBindingId;
}

// 대표 호출 위치 · CEffectV2Catalog::Stage_MoveBossValtanBinding
// 1u 값이 iMatchCount와 같은 경우 true를 반환한다.
static bool_t Resolve_UniqueStageBindingIndex(
	const vector<Client::EFFECT_V2_BINDING>& Bindings,
	const Client::EFFECT_V2_STAGE_BINDING_KEY& Key,
	size_t& iOutIndex,
	string& strOutError)
{
	size_t iMatchCount = 0u;

	for (size_t iIndex = 0u; iIndex < Bindings.size(); ++iIndex)
	{
		if (!Matches_StageBindingKey(Bindings[iIndex], Key))
		{
			continue;
		}

		iOutIndex = iIndex;
		++iMatchCount;
	}

	// 판단 1. 패턴·단계·자산 키가 정확히 한 행을 가리킬 때만 그 인덱스를 쓴다. 결과가 없거나 여럿이면 편집기가 임의의 첫 바인딩을 바꾸지 않도록 각각 진단한다.
	if (1u == iMatchCount)
	{
		return true;
	}

	if (0u == iMatchCount)
	{
		return Fail(strOutError, "Effect V2 Stage binding no longer exists. Refresh the catalog.");
	}

	return Fail(strOutError, "Effect V2 Stage binding identity is ambiguous. Refresh and repair the source.");
}

// 대표 호출 위치 · CEffectV2Catalog::Commit_BossValtanBindingsLocked (Bindings에 pCandidate->m_BossValtanBindings 전달)
// strPatternId, strStageId, strActionId, eClockBasis 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool_t Validate_NoLeafGroupClockOverlap(
	const vector<Client::EFFECT_V2_GROUP>& Groups,
	const vector<Client::EFFECT_V2_BINDING>& Bindings,
	string& strOutError)
{
	map<string, const Client::EFFECT_V2_GROUP*, std::less<>> GroupsById;

	for (const Client::EFFECT_V2_GROUP& Group : Groups)
	{
		GroupsById.emplace(Group.strGroupId, &Group);
	}

	for (const Client::EFFECT_V2_BINDING& LeafBinding : Bindings)
	{
		if (Client::EFFECT_V2_RESOURCE_KIND::LEAF != LeafBinding.eResourceKind)
		{
			continue;
		}

		for (const Client::EFFECT_V2_BINDING& GroupBinding : Bindings)
		{
			// 판단 1. 이번 순회가 찾는 패턴 ID는 GroupBinding다. LeafBinding.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Client::EFFECT_V2_RESOURCE_KIND::GROUP != GroupBinding.eResourceKind ||
				LeafBinding.strPatternId != GroupBinding.strPatternId ||
				LeafBinding.strStageId != GroupBinding.strStageId ||
				LeafBinding.strActionId != GroupBinding.strActionId ||
				LeafBinding.eClockBasis != GroupBinding.eClockBasis ||
				LeafBinding.strClipOccurrenceId != GroupBinding.strClipOccurrenceId ||
				LeafBinding.eRepeatPolicy != GroupBinding.eRepeatPolicy)
			{
				continue;
			}

			const auto Found = GroupsById.find(GroupBinding.strResourceId);

			// 판단 2. GroupsById의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (Found == GroupsById.end())
			{
				continue;
			}

			for (const Client::EFFECT_V2_GROUP_CHILD& Child : Found->second->Children)
			{
				const uint64_t iEffectiveStartMs =
					static_cast<uint64_t>(GroupBinding.iStartMs) + static_cast<uint64_t>(Child.iStartMs);

				if (Client::EFFECT_V2_RESOURCE_KIND::LEAF == Child.eResourceKind &&
					Child.strResourceId == LeafBinding.strResourceId && iEffectiveStartMs == LeafBinding.iStartMs)
				{
					return Fail(
						strOutError,
						"Effect V2 leaf overlaps the same leaf inside group '" + GroupBinding.strResourceId +
							"' at the same typed clock: " + LeafBinding.strResourceId);
				}
			}
		}
	}

	return true;
}

// 대표 호출 위치 · CEffectV2Catalog::Reload_BossValtan
// ValidGroups의 값을 출력 참조 Groups로 옮긴다.
static bool_t Isolate_InvalidCrossReferences(
	const vector<Client::EFFECT_V2_DOCUMENT>& Documents,
	vector<Client::EFFECT_V2_GROUP>& Groups,
	vector<Client::EFFECT_V2_BINDING>& Bindings,
	bool_t& bInOutBindingsComplete,
	vector<string>& Diagnostics,
	string& strOutError)
{
	if (!bInOutBindingsComplete)
	{
		return Fail(strOutError, "BOSS_VALTAN formatVersion 2 bindings cannot be admitted as a partial document.");
	}

	map<string, bool_t, std::less<>> DocumentIds;

	for (const Client::EFFECT_V2_DOCUMENT& Document : Documents)
	{
		DocumentIds.emplace(Document.strEffectId, true);
	}

	vector<Client::EFFECT_V2_GROUP> ValidGroups;
	ValidGroups.reserve(Groups.size());
	map<string, bool_t, std::less<>> GroupIds;

	// 판단 1. ValidGroups에 넣을 값은 Groups의 각 항목에서 가져온다.
	for (Client::EFFECT_V2_GROUP& Group : Groups)
	{
		string strReason;

		if (DocumentIds.contains(Group.strGroupId))
		{
			strReason = "groupId collides with an authored effect";
		}
		else if (GroupIds.contains(Group.strGroupId))
		{
			strReason = "duplicate groupId";
		}
		else
		{
			for (const Client::EFFECT_V2_GROUP_CHILD& Child : Group.Children)
			{
				if (Client::EFFECT_V2_RESOURCE_KIND::GROUP == Child.eResourceKind)
				{
					strReason = "nested groups are not supported by the current runtime: " + Child.strResourceId;
					break;
				}

				if (Client::EFFECT_V2_RESOURCE_KIND::LEAF != Child.eResourceKind ||
					!DocumentIds.contains(Child.strResourceId))
				{
					strReason = "missing authored leaf " + Child.strResourceId;
					break;
				}
			}
		}

		if (!strReason.empty())
		{
			Diagnose(Diagnostics, "Skipped Effect V2 group '" + Group.strGroupId + "': " + strReason + '.');
			continue;
		}

		GroupIds.emplace(Group.strGroupId, true);
		ValidGroups.push_back(std::move(Group));
	}

	Groups = std::move(ValidGroups);

	return Cross_Validate(Documents, Groups, Bindings, strOutError) &&
		   Validate_NoLeafGroupClockOverlap(Groups, Bindings, strOutError);
}

// 대표 호출 위치 · CEffectV2Catalog::Reload_BossValtan (반환값을 strIsolationSummary에 저장)
// Diagnostics가 비어 있는 경우 빈 값을 반환한다.
static string Format_IsolationSummary(const vector<string>& Diagnostics)
{
	// 판단 1. Diagnostics에서 처리할 원소가 하나도 없을 때 반환할 값은 {}이다. 이 경우 순회를 시작할 필요가 없다.
	if (Diagnostics.empty())
	{
		return {};
	}

	string strSummary =
		"Loaded the valid Effect V2 subset; isolated " + std::to_string(Diagnostics.size()) + " item(s).";
	const size_t iShown = (std::min)(Diagnostics.size(), size_t{3u});

	for (size_t iIndex = 0u; iIndex < iShown; ++iIndex)
	{
		strSummary += " " + Diagnostics[iIndex];
	}

	if (iShown < Diagnostics.size())
	{
		strSummary += " " + std::to_string(Diagnostics.size() - iShown) + " additional item(s) were isolated.";
	}

	return strSummary;
}

NS_BEGIN(Client)
// 이 객체에 저장된 m_iRevision 값을 반환한다.
uint64_t EFFECT_V2_CATALOG_SNAPSHOT::Get_Revision() const noexcept
{
	return m_iRevision;
}

// 0u 값이 m_iRevision와 다른지 확인한다.
bool_t EFFECT_V2_CATALOG_SNAPSHOT::Is_Ready() const noexcept
{
	return 0u != m_iRevision;
}
NS_END

// 소유 객체의 m_Documents에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
// 직접 호출 · SequencerPreview::Prepare_KoukuWorldResourcePreview(SequencerPreviewWorld.cpp)
const vector<Client::EFFECT_V2_DOCUMENT>& Client::EFFECT_V2_CATALOG_SNAPSHOT::Get_Documents() const noexcept
{
	return m_Documents;
}

// 소유 객체의 m_Groups에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
// 직접 호출 · Parse_ValtanOwnerSnapshots(EffectResourceCatalog.cpp)
const vector<Client::EFFECT_V2_GROUP>& Client::EFFECT_V2_CATALOG_SNAPSHOT::Get_Groups() const noexcept
{
	return m_Groups;
}

// 소유 객체의 m_BossValtanBindings에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
// 직접 호출 · Ensure_Bindings(EffectV2_Runtime.cpp)
const vector<Client::EFFECT_V2_BINDING>& Client::EFFECT_V2_CATALOG_SNAPSHOT::Get_BossValtanBindings() const noexcept
{
	return m_BossValtanBindings;
}

// 소유 객체의 m_Diagnostics에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
const vector<string>& Client::EFFECT_V2_CATALOG_SNAPSHOT::Get_Diagnostics() const noexcept
{
	return m_Diagnostics;
}

NS_BEGIN(Client)
// m_Diagnostics에 원소가 있으면 true다.
bool_t EFFECT_V2_CATALOG_SNAPSHOT::Has_IsolatedItems() const noexcept
{
	return !m_Diagnostics.empty();
}

// 현재 m_bBossValtanBindingsComplete 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
bool_t EFFECT_V2_CATALOG_SNAPSHOT::Can_MutateBossValtanBindings() const noexcept
{
	return m_bBossValtanBindingsComplete;
}

// 직접 호출 · CEffectV2Catalog::Mutate_BossValtanStageBinding
// Found 값이 m_Documents.end()와 다른 경우 그리고 Found->strEffectId 값이 strEffectId와 같은 경우 &*Found를 반환한다. 그 밖에는 nullptr를 반환한다.
const Client::EFFECT_V2_DOCUMENT* EFFECT_V2_CATALOG_SNAPSHOT::Find_Document(
	const string_view strEffectId) const noexcept
{
	const auto Found = std::lower_bound(
		m_Documents.begin(),
		m_Documents.end(),
		strEffectId,
		[](const EFFECT_V2_DOCUMENT& Document, const string_view Id)
		{
			return Document.strEffectId < Id;
		});

	return Found != m_Documents.end() && Found->strEffectId == strEffectId ? &*Found : nullptr;
}

// 직접 호출 · CEffectV2Catalog::Mutate_BossValtanStageBinding
// Found 값이 m_Groups.end()와 다른 경우 그리고 Found->strGroupId 값이 strGroupId와 같은 경우 &*Found를 반환한다. 그 밖에는 nullptr를 반환한다.
const Client::EFFECT_V2_GROUP* EFFECT_V2_CATALOG_SNAPSHOT::Find_Group(const string_view strGroupId) const noexcept
{
	const auto Found = std::lower_bound(
		m_Groups.begin(),
		m_Groups.end(),
		strGroupId,
		[](const EFFECT_V2_GROUP& Group, const string_view Id)
		{
			return Group.strGroupId < Id;
		});

	return Found != m_Groups.end() && Found->strGroupId == strGroupId ? &*Found : nullptr;
}
NS_END

// 반환할 Key의 strBindingId에 Binding.strBindingId를 기록한다. strResourceId에는 Binding.strResourceId를 대응시킨다.
Client::EFFECT_V2_STAGE_BINDING_KEY Client::EFFECT_V2_STAGE_BINDING_KEY::From_Binding(const EFFECT_V2_BINDING& Binding)
{
	EFFECT_V2_STAGE_BINDING_KEY Key;
	Key.strBindingId = Binding.strBindingId;
	Key.bGroup = EFFECT_V2_RESOURCE_KIND::GROUP == Binding.eResourceKind;
	Key.strResourceId = Binding.strResourceId;
	Key.strPatternId = Binding.strPatternId;
	Key.strStageId = Binding.strStageId;
	Key.strActionId = Binding.strActionId;
	Key.iStartMs = Binding.iStartMs;

	return Key;
}

Client::EFFECT_V2_STAGE_BINDING_KEY Client::EFFECT_V2_STAGE_BINDING_KEY::From_StageBinding(
	const EFFECT_V2_BINDING& Binding)
{
	return From_Binding(Binding);
}

NS_BEGIN(Client)

// 처음 호출될 때 생성한 함수 지역 CEffectV2Catalog 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · CClientReplication::Spawn_CombatObjectPresentation(ClientReplication.cpp)
CEffectV2Catalog& CEffectV2Catalog::Get()
{
	static CEffectV2Catalog Instance;

	return Instance;
}

bool_t CEffectV2Catalog::Read_Inventory(vector<EFFECT_V2_RESOURCE_SUMMARY>& OutRows, string& strOutError) const
{
	try
	{
		vector<EFFECT_V2_RESOURCE_SUMMARY> Rows;

		for (const EFFECT_V2_RESOURCE_KIND Kind : {EFFECT_V2_RESOURCE_KIND::LEAF, EFFECT_V2_RESOURCE_KIND::GROUP})
		{
			const bool bGroup = EFFECT_V2_RESOURCE_KIND::GROUP == Kind;
			const auto Directory =
				bGroup ? CEffectV2Document::Group_Directory() : CEffectV2Document::Document_Directory();
			error_code Error;

			if (!std::filesystem::exists(Directory, Error) && !Error)
			{
				continue;
			}

			vector<string> Ids, Diagnostics;

			if (!Enumerate_StableIds(Directory, bGroup ? GROUP_SUFFIX : DOCUMENT_SUFFIX, Ids, Diagnostics, strOutError))
			{
				return false;
			}

			for (const string& Id : Ids)
			{
				EFFECT_V2_RESOURCE_SUMMARY Row;
				Row.eKind = Kind;
				Row.strResourceId = Id;
				Row.strCategory = bGroup ? "Composite" : "Effect";
				string Text;
				DATA_JSON_VALUE Root;
				const auto Path = Directory / (Id + string(bGroup ? GROUP_SUFFIX : DOCUMENT_SUFFIX));

				if (Read_TextFile(Path, Text, Row.strStatus) && CDataJson::Parse(Text, Root, Row.strStatus))
				{
					const auto* pId = Root.Find(bGroup ? "groupId" : "effectId");
					const auto* pSchema = Root.Find("schema");
					const auto* pVersion = Root.Find("formatVersion");

					if (!Root.Is_Object() || !pId || !pId->Is_String() || pId->Get_String() != Id || !pSchema ||
						!pSchema->Is_String() ||
						pSchema->Get_String() != (bGroup ? "lostark.effect-v2-group" : "lostark.effect-v2") ||
						!pVersion || !pVersion->Is_Number() || pVersion->Get_Number() != (bGroup ? 2.0 : 1.0))
					{
						Row.strStatus = "Resource metadata schema/version/filename identity mismatch.";
					}

					if (const auto* pName = Root.Find("displayName"))
					{
						// 판단 1. pName의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
						if (pName->Is_String() && CEffectV2Document::Is_ValidDisplayName(pName->Get_String()))
						{
							Row.strDisplayName = pName->Get_String();
						}
						else
						{
							Row.strStatus = "Resource displayName is invalid.";
						}
					}

					double DurationMs = 0.0;

					if (bGroup)
					{
						const auto* Duration = Root.Find("durationMs");

						if (Duration && Duration->Is_Number())
						{
							DurationMs = Duration->Get_Number();
						}
					}
					else if (const auto* Params = Root.Find("params"))
					{
						const auto* Lifetime = Params->Find("lifetime");
						const auto* Rate = Params->Find("playRate");
						const double PlaybackRate = Rate && Rate->Is_Number() ? Rate->Get_Number() : 1.0;

						if (Lifetime && Lifetime->Is_Number() && std::isfinite(PlaybackRate) && PlaybackRate > 0.0)
						{
							DurationMs = Lifetime->Get_Number() * 1000.0 / PlaybackRate;
						}
					}

					if (std::isfinite(DurationMs) && DurationMs > 0.0 && DurationMs <= 600000.0)
					{
						Row.iDurationMs = static_cast<uint32_t>((std::max)(1.0, std::ceil(DurationMs)));
					}

					if (!bGroup)
					{
						if (const auto* pType = Root.Find("effectType"); pType && pType->Is_String())
						{
							Row.strCategory = pType->Get_String();
						}
					}
				}

				Rows.push_back(std::move(Row));
			}
		}

		std::sort(
			Rows.begin(),
			Rows.end(),
			[](const auto& Left, const auto& Right)
			{
				return Left.strResourceId < Right.strResourceId;
			});
		OutRows = std::move(Rows);
		strOutError.clear();
		return true;
	}
	catch (const exception& Error)
	{
		return Fail(strOutError, Error.what());
	}
}

// 직접 호출 · SequencerPreview::Prepare_KoukuWorldResourcePreview(SequencerPreviewWorld.cpp)
// Documents, Groups, pOutSnapshot를 Create_ResourceSnapshot에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffectV2Catalog::Load_ResourceSnapshot(
	const EFFECT_V2_RESOURCE_KIND eKind,
	const string& strResourceId,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& pOutSnapshot,
	string& strOutError) const
{
	vector<EFFECT_V2_DOCUMENT> Documents;
	vector<EFFECT_V2_GROUP> Groups;
	set<string> LeafIds;

	// 판단 1. EFFECT_V2_RESOURCE_KIND::LEAF 상태에 들어온 경우의 동작은 insert 호출로 처리한다.
	if (EFFECT_V2_RESOURCE_KIND::LEAF == eKind)
	{
		LeafIds.insert(strResourceId);
	}
	else if (EFFECT_V2_RESOURCE_KIND::GROUP == eKind)
	{
		EFFECT_V2_GROUP Group;

		// 판단 1-1. Fail도 strResourceId를 사용하므로 먼저 Load_GroupFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CEffectV2Document::Load_GroupFile(strResourceId, Group, strOutError))
		{
			return false;
		}

		for (const auto& Child : Group.Children)
		{
			if (EFFECT_V2_RESOURCE_KIND::LEAF != Child.eResourceKind)
			{
				return Fail(strOutError, "Nested Effect V2 groups are not supported: " + Child.strResourceId);
			}

			LeafIds.insert(Child.strResourceId);
		}

		Groups.push_back(std::move(Group));
	}
	else
	{
		return Fail(strOutError, "Unsupported selected Effect resource kind.");
	}

	// 판단 2. Documents에 넣을 값은 LeafIds의 각 항목에서 가져온다.
	for (const auto& Id : LeafIds)
	{
		EFFECT_V2_DOCUMENT Document;

		if (!CEffectV2Document::Load_DocumentFile(Id, Document, strOutError))
		{
			return false;
		}

		Documents.push_back(std::move(Document));
	}

	return Create_ResourceSnapshot(Documents, Groups, pOutSnapshot, strOutError);
}

// Staged의 내용을 pOutSnapshot로 이동해 보관한다. Staged->m_Documents 항목을 strEffectId 값의 오름차순으로 정렬한다.
bool_t CEffectV2Catalog::Create_ResourceSnapshot(
	const vector<EFFECT_V2_DOCUMENT>& Documents,
	const vector<EFFECT_V2_GROUP>& Groups,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& pOutSnapshot,
	string& strOutError) const
{
	try
	{
		if (Documents.empty())
		{
			return Fail(strOutError, "Selected Effect closure has no leaf documents.");
		}

		auto Staged = std::make_shared<EFFECT_V2_CATALOG_SNAPSHOT>();

		// 판단 1. Staged->m_Documents에 넣을 값은 Documents의 각 항목에서 가져온다.
		for (const EFFECT_V2_DOCUMENT& Document : Documents)
		{
			if (Document.eType < EFFECT_V2_TYPE::MESH || Document.eType >= EFFECT_V2_TYPE::END)
			{
				return Fail(strOutError, "Selected Effect has an invalid type.");
			}

			EFFECT_V2_DOCUMENT Parsed;

			if (!CEffectV2Document::Parse_Document(
					CEffectV2Document::Serialize_Document(Document),
					Parsed,
					strOutError))
			{
				strOutError = Document.strEffectId + ": " + strOutError;
				return false;
			}

			Staged->m_Documents.push_back(std::move(Parsed));
		}

		for (const EFFECT_V2_GROUP& Group : Groups)
		{
			EFFECT_V2_GROUP Parsed;

			if (!CEffectV2Document::Parse_Group(CEffectV2Document::Serialize_Group(Group), Parsed, strOutError))
			{
				strOutError = Group.strGroupId + ": " + strOutError;
				return false;
			}

			Staged->m_Groups.push_back(std::move(Parsed));
		}

		if (!Cross_Validate(Staged->m_Documents, Staged->m_Groups, {}, strOutError))
		{
			return false;
		}

		std::sort(
			Staged->m_Documents.begin(),
			Staged->m_Documents.end(),
			[](const auto& Left, const auto& Right)
			{
				return Left.strEffectId < Right.strEffectId;
			});
		std::sort(
			Staged->m_Groups.begin(),
			Staged->m_Groups.end(),
			[](const auto& Left, const auto& Right)
			{
				return Left.strGroupId < Right.strGroupId;
			});
		static atomic<uint64_t> NextRevision{1u};
		Staged->m_iRevision = NextRevision.fetch_add(1u);
		Staged->m_bBossValtanBindingsComplete = false;
		pOutSnapshot = std::move(Staged);
		strOutError.clear();
		return true;
	}
	catch (const exception& Error)
	{
		return Fail(strOutError, Error.what());
	}
}

// pStaged의 내용을 m_pSnapshot로 이동해 보관한다. 입력 strOutError와 StagedDocuments, Diagnostics를 Stage_Documents에 전달한다.
bool_t CEffectV2Catalog::Reload_BossValtan(string& strOutError)
{
	string runtimeStatus;
	(void)Reload_BossValtanRuntime(runtimeStatus);

	try
	{
		{
			const lock_guard Lock(m_SnapshotMutex);

			if (m_bBossValtanBindingDraftDirty)
			{
				return Fail(
					strOutError,
					"Effect V2 bindings have an unsaved Composition draft. Use the Workbench Save before loading from disk.");
			}
		}
		vector<EFFECT_V2_DOCUMENT> StagedDocuments;
		vector<EFFECT_V2_GROUP> StagedGroups;
		vector<EFFECT_V2_BINDING> StagedBindings;
		vector<EFFECT_V2_RESOURCE_READ_ROW> StagedDocumentReadRows;
		vector<EFFECT_V2_RESOURCE_READ_ROW> StagedGroupReadRows;
		vector<string> Diagnostics;
		bool_t bBindingsComplete = true;

		// 판단 1-1. 문서·그룹·발탄 바인딩을 임시 표에 읽은 뒤 서로의 참조가 깨진 자료를 격리한다.
		// 어느 단계에서 실패해도 이 후보를 현재 카탈로그로 넘기지 않는다.
		if (!Stage_Documents(StagedDocuments, Diagnostics, strOutError, &StagedDocumentReadRows) ||
			!Stage_Groups(StagedGroups, Diagnostics, strOutError, &StagedGroupReadRows) ||
			!Stage_BossValtanBindings(StagedBindings, bBindingsComplete, Diagnostics, strOutError) ||
			!Isolate_InvalidCrossReferences(
				StagedDocuments,
				StagedGroups,
				StagedBindings,
				bBindingsComplete,
				Diagnostics,
				strOutError))
		{
			return false;
		}

		auto pStaged = std::make_shared<EFFECT_V2_CATALOG_SNAPSHOT>();
		pStaged->m_Documents = std::move(StagedDocuments);
		pStaged->m_Groups = std::move(StagedGroups);
		pStaged->m_BossValtanBindings = std::move(StagedBindings);
		pStaged->m_ResourceReadRows = std::move(StagedGroupReadRows);
		pStaged->m_ResourceReadRows.insert(
			pStaged->m_ResourceReadRows.end(),
			std::make_move_iterator(StagedDocumentReadRows.begin()),
			std::make_move_iterator(StagedDocumentReadRows.end()));
		pStaged->m_Diagnostics = std::move(Diagnostics);
		pStaged->m_bBossValtanBindingsComplete = bBindingsComplete;

		const string strIsolationSummary = Format_IsolationSummary(pStaged->m_Diagnostics);

		{
			const lock_guard Lock(m_SnapshotMutex);
			const uint64_t iPreviousRevision = nullptr != m_pSnapshot ? m_pSnapshot->Get_Revision() : 0u;

			if ((numeric_limits<uint64_t>::max)() == iPreviousRevision)
			{
				return Fail(strOutError, "Effect V2 catalog revision is exhausted.");
			}

			pStaged->m_iRevision = iPreviousRevision + 1u;
			m_pSnapshot = std::move(pStaged);
			m_strBossValtanBindingDraftBaselineBytes.clear();
			m_bBossValtanBindingDraftDirty = false;
		}
		strOutError = strIsolationSummary;
		return true;
	}
	catch (const exception& Exception)
	{
		return Fail(strOutError, "Effect V2 catalog reload failed before commit: " + string(Exception.what()));
	}
	catch (...)
	{
		return Fail(strOutError, "Effect V2 catalog reload failed before commit.");
	}
}

// staged의 내용을 m_pRuntimeSnapshot로 이동해 보관한다. 입력 strOutError와 documents, diagnostics를 Stage_Documents에 전달한다.
bool_t CEffectV2Catalog::Reload_BossValtanRuntime(string& strOutError)
{
	vector<EFFECT_V2_DOCUMENT> documents;
	vector<EFFECT_V2_GROUP> groups;
	vector<EFFECT_V2_BINDING> bindings;
	vector<string> diagnostics;
	string text;

	if (!Stage_Documents(documents, diagnostics, strOutError) || !Stage_Groups(groups, diagnostics, strOutError) ||
		!Read_TextFile(
			CProjectDataRoot::Resolve(L"Valtan/Published/BOSS_VALTAN.effectv2bindings.json"),
			text,
			strOutError) ||
		!CEffectV2Document::Parse_Bindings(text, BOSS_VALTAN_ARCHETYPE_ID, bindings, strOutError) ||
		!Cross_Validate(documents, groups, bindings, strOutError) ||
		!Validate_NoLeafGroupClockOverlap(groups, bindings, strOutError))
	{
		return false;
	}

	auto staged = std::make_shared<EFFECT_V2_CATALOG_SNAPSHOT>();
	staged->m_Documents = std::move(documents);
	staged->m_Groups = std::move(groups);
	staged->m_BossValtanBindings = std::move(bindings);
	staged->m_Diagnostics = std::move(diagnostics);

	const lock_guard lock(m_SnapshotMutex);
	staged->m_iRevision = m_pRuntimeSnapshot ? m_pRuntimeSnapshot->Get_Revision() + 1u : 1u;
	m_pRuntimeSnapshot = std::move(staged);

	return true;
}

// m_pRuntimeSnapshot 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
shared_ptr<const Client::EFFECT_V2_CATALOG_SNAPSHOT> CEffectV2Catalog::Get_RuntimeSnapshot() const
{
	const lock_guard lock(m_SnapshotMutex);

	return m_pRuntimeSnapshot;
}

// pStaged의 내용을 m_pSnapshot로 이동해 보관한다. 입력 strOutError와 StagedDocuments, Diagnostics를 Stage_Documents에 전달한다.
bool_t CEffectV2Catalog::Discard_BossValtanBindingDraftAndReload(string& strOutError)
{
	try
	{
		vector<EFFECT_V2_DOCUMENT> StagedDocuments;
		vector<EFFECT_V2_GROUP> StagedGroups;
		vector<EFFECT_V2_BINDING> StagedBindings;
		vector<EFFECT_V2_RESOURCE_READ_ROW> StagedDocumentReadRows;
		vector<EFFECT_V2_RESOURCE_READ_ROW> StagedGroupReadRows;
		vector<string> Diagnostics;
		bool_t bBindingsComplete = true;

		// 판단 1-1. 이번 요청의 문서·그룹·발탄 바인딩을 같은 시점의 임시 표로 읽고 교차 참조를 확인한다.
		// 일부 표만 읽혔을 때는 그 조합으로 다음 처리를 하지 않는다.
		if (!Stage_Documents(StagedDocuments, Diagnostics, strOutError, &StagedDocumentReadRows) ||
			!Stage_Groups(StagedGroups, Diagnostics, strOutError, &StagedGroupReadRows) ||
			!Stage_BossValtanBindings(StagedBindings, bBindingsComplete, Diagnostics, strOutError) ||
			!Isolate_InvalidCrossReferences(
				StagedDocuments,
				StagedGroups,
				StagedBindings,
				bBindingsComplete,
				Diagnostics,
				strOutError))
		{
			return false;
		}

		auto pStaged = std::make_shared<EFFECT_V2_CATALOG_SNAPSHOT>();
		pStaged->m_Documents = std::move(StagedDocuments);
		pStaged->m_Groups = std::move(StagedGroups);
		pStaged->m_BossValtanBindings = std::move(StagedBindings);
		pStaged->m_ResourceReadRows = std::move(StagedGroupReadRows);
		pStaged->m_ResourceReadRows.insert(
			pStaged->m_ResourceReadRows.end(),
			std::make_move_iterator(StagedDocumentReadRows.begin()),
			std::make_move_iterator(StagedDocumentReadRows.end()));
		pStaged->m_Diagnostics = std::move(Diagnostics);
		pStaged->m_bBossValtanBindingsComplete = bBindingsComplete;

		const string strIsolationSummary = Format_IsolationSummary(pStaged->m_Diagnostics);
		bool_t bDiscardedDraft = false;

		{
			const lock_guard Lock(m_SnapshotMutex);
			const uint64_t iPreviousRevision = nullptr != m_pSnapshot ? m_pSnapshot->Get_Revision() : 0u;

			if ((numeric_limits<uint64_t>::max)() == iPreviousRevision)
			{
				return Fail(strOutError, "Effect V2 catalog revision is exhausted.");
			}

			pStaged->m_iRevision = iPreviousRevision + 1u;
			bDiscardedDraft = m_bBossValtanBindingDraftDirty;
			m_pSnapshot = std::move(pStaged);
			m_strBossValtanBindingDraftBaselineBytes.clear();
			m_bBossValtanBindingDraftDirty = false;
		}
		CEffectV2Runtime::Invalidate_Caches();
		strOutError =
			bDiscardedDraft
				? "Discarded the unsaved Effect V2 BOSS_VALTAN binding draft and reloaded the physical owner. " +
					  strIsolationSummary
				: "Reloaded the Effect V2 BOSS_VALTAN owner; no draft required discard. " + strIsolationSummary;
		return true;
	}
	catch (const exception& Exception)
	{
		return Fail(
			strOutError,
			"Effect V2 discard/reload failed before commit; the previous snapshot was preserved: " +
				string(Exception.what()));
	}
	catch (...)
	{
		return Fail(strOutError, "Effect V2 discard/reload failed before commit; the previous snapshot was preserved.");
	}
}

// 직접 호출 · CValtanActionWorkbench::Render_EffectResourceTab(ValtanActionWorkbench.cpp)
// 리소스와 단계 식별값으로 바인딩 키를 구성해 APPEND_BINDING 변경을 임시로 준비한다.
bool_t CEffectV2Catalog::Stage_AppendBossValtanStageBinding(
	const string& strResourceId,
	const bool_t bGroup,
	const string& strPatternId,
	const string& strStageId,
	const string& strActionId,
	const uint32_t iStartMs,
	string& strOutError)
{
	EFFECT_V2_STAGE_BINDING_KEY Key{};
	Key.strResourceId = strResourceId;
	Key.bGroup = bGroup;
	Key.strPatternId = strPatternId;
	Key.strStageId = strStageId;
	Key.strActionId = strActionId;
	Key.iStartMs = iStartMs;

	return Mutate_BossValtanStageBinding(Key, iStartMs, BOSS_VALTAN_BINDING_MUTATION::APPEND_BINDING, strOutError);
}

bool_t CEffectV2Catalog::Stage_AppendBossValtanBindings(
	const vector<EFFECT_V2_BINDING>& Sources, vector<string>& OutBindingIds, string& strOutError)
{
	if (Sources.empty() || Sources.size() > 128u)
	{
		return Fail(strOutError, "Effect paste requires between one and 128 bindings.");
	}

	try
	{
		const lock_guard Lock(m_SnapshotMutex);

		if (!m_pSnapshot || !m_pSnapshot->Is_Ready())
		{
			return Fail(strOutError, "Reload the Effect V2 catalog before pasting.");
		}

		auto candidate = m_pSnapshot->m_BossValtanBindings;
		vector<string> created;

		// 판단 1. created에 넣을 값은 Sources의 각 항목에서 가져온다.
		for (auto binding : Sources)
		{
			if (!Validate_StageBindingAppendRequest(EFFECT_V2_STAGE_BINDING_KEY::From_Binding(binding), strOutError))
			{
				return false;
			}

			binding.strBindingId = Generate_StableBindingId(candidate, binding);

			if (binding.strBindingId.empty())
			{
				return Fail(strOutError, "Effect paste exhausted stable binding identities.");
			}

			created.push_back(binding.strBindingId);
			candidate.push_back(std::move(binding));
		}

		if (!Commit_BossValtanBindingsLocked(std::move(candidate), "paste", strOutError))
		{
			return false;
		}

		OutBindingIds = std::move(created);
		return true;
	}
	catch (const exception& error)
	{
		return Fail(strOutError, "Effect paste failed before commit: " + string(error.what()));
	}
}

// 입력 bindings와 "Undo / Redo", status를 Commit_BossValtanBindingsLocked에 전달한다.
bool_t CEffectV2Catalog::Restore_BossValtanBindingHistory(const vector<EFFECT_V2_BINDING>& bindings, string& status)
{
	lock_guard<recursive_mutex> lock(m_SnapshotMutex);

	// 판단 1. m_pSnapshot의 멤버 m_BossValtanBindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pSnapshot)
	{
		status = "Reload the Effect catalog before Undo / Redo.";
		return false;
	}

	const auto bytes = CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, bindings);

	if (bytes == CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, m_pSnapshot->m_BossValtanBindings))
	{
		return true;
	}

	if (!Commit_BossValtanBindingsLocked(bindings, "Undo / Redo", status))
	{
		return false;
	}

	vector<EFFECT_V2_BINDING> baseline;
	string diagnostic;

	if (CEffectV2Document::Parse_Bindings(
			m_strBossValtanBindingDraftBaselineBytes,
			BOSS_VALTAN_ARCHETYPE_ID,
			baseline,
			diagnostic) &&
		bytes == CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, baseline))
	{
		m_bBossValtanBindingDraftDirty = false;
		m_strBossValtanBindingDraftBaselineBytes.clear();
	}

	return true;
}

bool_t CEffectV2Catalog::Apply_BossValtanBindingDraftTransaction(
	const function<bool_t(string&)>& Mutation, string& strOutError)
{
	// 판단 1. 변경 콜백이 있어야 발탄 V2 바인딩 초안 트랜잭션을 실행한다. 실패는 오류 문자열로 전달한다.
	if (!Mutation)
	{
		return Fail(strOutError, "Effect draft transaction has no mutation.");
	}

	// Keep readers and reload commits outside the complete multi-owner edit. The
	// recursive lock permits the same thread's existing staged mutation APIs.
	const lock_guard Lock(m_SnapshotMutex);
	const auto snapshot = m_pSnapshot;
	const auto baseline = m_strBossValtanBindingDraftBaselineBytes;
	const bool_t dirty = m_bBossValtanBindingDraftDirty;

	try
	{
		if (Mutation(strOutError))
		{
			return true;
		}
	}
	catch (const exception& error)
	{
		strOutError = "Effect draft transaction rolled back: " + string(error.what());
	}
	catch (...)
	{
		strOutError = "Effect draft transaction rolled back after an unexpected failure.";
	}

	m_pSnapshot = snapshot;
	m_strBossValtanBindingDraftBaselineBytes = baseline;
	m_bBossValtanBindingDraftDirty = dirty;

	return false;
}

// Keys가 비어 있는 경우 true를 반환한다. "stage delete", strOutError를 Commit_BossValtanBindingsLocked에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffectV2Catalog::Stage_RemoveBossValtanBindings(
	const vector<EFFECT_V2_STAGE_BINDING_KEY>& Keys, string& strOutError)
{
	// 판단 1. Keys에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Keys.empty())
	{
		return true;
	}

	try
	{
		const lock_guard Lock(m_SnapshotMutex);

		if (!m_pSnapshot || !m_pSnapshot->Is_Ready() || !m_pSnapshot->Can_MutateBossValtanBindings())
		{
			return Fail(strOutError, "Stage Delete requires the complete Effect V2 binding view.");
		}

		auto candidate = m_pSnapshot->m_BossValtanBindings;

		// 판단 2. Keys에서 key에 대응하는 항목을 찾기 위해 key를 하나씩 대조한다.
		for (const auto& key : Keys)
		{
			size_t index = 0u;

			// 판단 2-1. candidate.erase도 candidate를 사용하므로 먼저 Resolve_UniqueStageBindingIndex의 결과를 확인한다. 이 경우에는
			// false를 반환한다.
			if (!Validate_StageBindingIdentity(key, strOutError) ||
				!Resolve_UniqueStageBindingIndex(candidate, key, index, strOutError))
			{
				return false;
			}

			const auto& binding = candidate[index];

			if (binding.strPatternId != key.strPatternId || binding.strStageId != key.strStageId ||
				binding.strActionId != key.strActionId || binding.strResourceId != key.strResourceId ||
				binding.iStartMs != key.iStartMs ||
				(EFFECT_V2_RESOURCE_KIND::GROUP == binding.eResourceKind) != key.bGroup)
			{
				return Fail(
					strOutError,
					"Stage Delete found a changed Effect binding; the entire draft was preserved.");
			}

			candidate.erase(candidate.begin() + static_cast<ptrdiff_t>(index));
		}

		return Commit_BossValtanBindingsLocked(std::move(candidate), "stage delete", strOutError);
	}
	catch (const exception& error)
	{
		return Fail(strOutError, "Stage Delete failed before Effect commit: " + string(error.what()));
	}
}

bool_t CEffectV2Catalog::Stage_RemoveBossValtanStageBinding(const EFFECT_V2_STAGE_BINDING_KEY& Key, string& strOutError)
{
	return Mutate_BossValtanStageBinding(Key, Key.iStartMs, BOSS_VALTAN_BINDING_MUTATION::REMOVE_BINDING, strOutError);
}

// 직접 호출 · CValtanActionWorkbench::Duplicate_SelectedTimelineBox(ValtanActionWorkbench.cpp)
// SourceKey, iDuplicateStartMs, BOSS_VALTAN_BINDING_MUTATION::DUPLICATE_BINDING를 Mutate_BossValtanStageBinding에 전달해 얻은 결과를 반환한다.
bool_t CEffectV2Catalog::Stage_DuplicateBossValtanStageBinding(
	const EFFECT_V2_STAGE_BINDING_KEY& SourceKey, const uint32_t iDuplicateStartMs, string& strOutError)
{
	return Mutate_BossValtanStageBinding(
		SourceKey,
		iDuplicateStartMs,
		BOSS_VALTAN_BINDING_MUTATION::DUPLICATE_BINDING,
		strOutError);
}

// SourceKey로 찾은 발탄 단계 바인딩의 시작 시간(밀리초)만 변경하도록 UPDATE_BINDING_START 요청을 준비한다.
bool_t CEffectV2Catalog::Stage_UpdateBossValtanStageBindingStart(
	const EFFECT_V2_STAGE_BINDING_KEY& SourceKey, const uint32_t iNewStartMs, string& strOutError)
{
	return Mutate_BossValtanStageBinding(
		SourceKey,
		iNewStartMs,
		BOSS_VALTAN_BINDING_MUTATION::UPDATE_BINDING_START,
		strOutError);
}

// Validate_StageBindingIdentity(Key, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. "detail update", strOutError를 Commit_BossValtanBindingsLocked에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffectV2Catalog::Stage_UpdateBossValtanBinding(const EFFECT_V2_BINDING& Candidate, string& strOutError)
{
	const EFFECT_V2_STAGE_BINDING_KEY Key = EFFECT_V2_STAGE_BINDING_KEY::From_Binding(Candidate);

	// 판단 1. Resolve_UniqueStageBindingIndex도 Key를 사용하므로 먼저 Validate_StageBindingIdentity의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Validate_StageBindingIdentity(Key, strOutError))
	{
		return false;
	}

	try
	{
		const lock_guard Lock(m_SnapshotMutex);

		if (nullptr == m_pSnapshot || !m_pSnapshot->Is_Ready())
		{
			return Fail(strOutError, "Reload the Effect V2 catalog before editing a binding.");
		}

		vector<EFFECT_V2_BINDING> Bindings = m_pSnapshot->m_BossValtanBindings;
		size_t iSource = 0u;

		if (!Resolve_UniqueStageBindingIndex(Bindings, Key, iSource, strOutError))
		{
			return false;
		}

		const EFFECT_V2_BINDING& Source = Bindings[iSource];

		if (Candidate.strPatternId != Source.strPatternId || Candidate.strStageId != Source.strStageId ||
			Candidate.strActionId != Source.strActionId || Candidate.eResourceKind != Source.eResourceKind ||
			Candidate.strResourceId != Source.strResourceId)
		{
			return Fail(strOutError, "Effect V2 detail edit cannot replace its owning scope or resource.");
		}

		Bindings[iSource] = Candidate;
		return Commit_BossValtanBindingsLocked(std::move(Bindings), "detail update", strOutError);
	}
	catch (const exception& Exception)
	{
		return Fail(strOutError, "Effect V2 detail edit failed before commit: " + string(Exception.what()));
	}
	catch (...)
	{
		return Fail(strOutError, "Effect V2 detail edit failed before commit.");
	}
}

// 직접 호출 · CValtanActionWorkbench::Stage_TimelineGroupEdit(ValtanActionWorkbench.cpp)
// Validate_StageBindingIdentity에서 SourceKey, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectV2Catalog::Stage_MoveBossValtanBinding(
	const EFFECT_V2_STAGE_BINDING_KEY& SourceKey,
	const string& strTargetStageId,
	const string& strTargetActionId,
	const string& strTargetClipOccurrenceId,
	const uint32_t iTargetStartMs,
	string& strOutError)
{
	// 판단 1. Resolve_UniqueStageBindingIndex도 SourceKey를 사용하므로 먼저 Validate_StageBindingIdentity의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_StageBindingIdentity(SourceKey, strOutError))
	{
		return false;
	}

	try
	{
		const lock_guard Lock(m_SnapshotMutex);

		if (!m_pSnapshot || !m_pSnapshot->Is_Ready())
		{
			return Fail(strOutError, "Reload the Effect V2 catalog before moving a binding.");
		}

		vector<EFFECT_V2_BINDING> Bindings = m_pSnapshot->m_BossValtanBindings;
		size_t Index = 0u;

		if (!Resolve_UniqueStageBindingIndex(Bindings, SourceKey, Index, strOutError))
		{
			return false;
		}

		const auto& Source = Bindings[Index];
		const auto CurrentKey = EFFECT_V2_STAGE_BINDING_KEY::From_Binding(Source);

		if (CurrentKey.strPatternId != SourceKey.strPatternId || CurrentKey.strStageId != SourceKey.strStageId ||
			CurrentKey.strActionId != SourceKey.strActionId || CurrentKey.strResourceId != SourceKey.strResourceId ||
			CurrentKey.bGroup != SourceKey.bGroup || CurrentKey.iStartMs != SourceKey.iStartMs)
		{
			return Fail(strOutError, "Effect V2 move source changed; the existing draft was preserved.");
		}

		if ((Source.eClockBasis == EFFECT_V2_CLOCK_BASIS::STAGE && !strTargetClipOccurrenceId.empty()) ||
			(Source.eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE && strTargetClipOccurrenceId.empty()))
		{
			return Fail(strOutError, "Effect V2 move must preserve its Stage or Animation clock policy.");
		}

		auto Candidate = Source;
		Candidate.strStageId = strTargetStageId;
		Candidate.strActionId = strTargetActionId;
		Candidate.strClipOccurrenceId = strTargetClipOccurrenceId;
		Candidate.iStartMs = iTargetStartMs;

		if (!Validate_StageBindingAppendRequest(EFFECT_V2_STAGE_BINDING_KEY::From_Binding(Candidate), strOutError))
		{
			return false;
		}

		Bindings[Index] = std::move(Candidate);
		return Commit_BossValtanBindingsLocked(std::move(Bindings), "move", strOutError);
	}
	catch (const exception& Error)
	{
		return Fail(strOutError, "Effect V2 move failed before commit: " + string(Error.what()));
	}
	catch (...)
	{
		return Fail(strOutError, "Effect V2 move failed before commit.");
	}
}

// m_bBossValtanBindingDraftDirty 조건이 꺼진 경우 true를 반환한다. 0u 값을 인자 iOutDraftRevision에 기록한다. ReadSetDocument의 str 결과를 strOutResourceReadSetBytes에 기록한다.
bool_t CEffectV2Catalog::Prepare_BossValtanBindingDraftSave(
	string& strOutBaselineBytes,
	string& strOutCandidateBytes,
	string& strOutResourceReadSetBytes,
	uint64_t& iOutDraftRevision,
	bool_t& bOutDirty,
	string& strOutError) const
{
	strOutBaselineBytes.clear();
	strOutCandidateBytes.clear();
	strOutResourceReadSetBytes.clear();
	iOutDraftRevision = 0u;
	bOutDirty = false;

	const lock_guard Lock(m_SnapshotMutex);

	if (!m_bBossValtanBindingDraftDirty)
	{
		strOutError = "Effect V2 binding owner has no staged Composition changes.";
		return true;
	}

	if (nullptr == m_pSnapshot || !m_pSnapshot->Is_Ready() || !m_pSnapshot->Can_MutateBossValtanBindings() ||
		m_strBossValtanBindingDraftBaselineBytes.empty())
	{
		return Fail(strOutError, "Effect V2 binding draft cannot be prepared from an incomplete catalog snapshot.");
	}

	const string Candidate =
		CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, m_pSnapshot->m_BossValtanBindings);
	vector<EFFECT_V2_BINDING> Parsed;

	if (!CEffectV2Document::Parse_Bindings(Candidate, BOSS_VALTAN_ARCHETYPE_ID, Parsed, strOutError) ||
		!Cross_Validate(m_pSnapshot->m_Documents, m_pSnapshot->m_Groups, Parsed, strOutError) ||
		!Validate_NoLeafGroupClockOverlap(m_pSnapshot->m_Groups, Parsed, strOutError))
	{
		strOutError = "Effect V2 binding draft validation failed: " + strOutError;
		return false;
	}

	vector<EFFECT_V2_BINDING> DiskBindings;
	vector<string> DiskDiagnostics;
	bool_t bDiskComplete = true;
	string strDiskSourceBytes;

	if (!Stage_BossValtanBindings(DiskBindings, bDiskComplete, DiskDiagnostics, strOutError, &strDiskSourceBytes) ||
		!bDiskComplete || strDiskSourceBytes != m_strBossValtanBindingDraftBaselineBytes)
	{
		return Fail(
			strOutError,
			"Effect V2 binding source changed after this Composition draft began; Load before saving.");
	}

	using READ_KEY = pair<string, string>;
	map<READ_KEY, const EFFECT_V2_RESOURCE_READ_ROW*> ReadRowsByKey;

	for (const EFFECT_V2_RESOURCE_READ_ROW& Row : m_pSnapshot->m_ResourceReadRows)
	{
		const READ_KEY Key{Resource_KindKey(Row.eKind), Row.strResourceId};

		if (!ReadRowsByKey.emplace(Key, &Row).second)
		{
			return Fail(
				strOutError,
				"Effect V2 catalog Reload captured a duplicate resource read-set row: " + Row.strResourceId);
		}
	}

	map<READ_KEY, const EFFECT_V2_RESOURCE_READ_ROW*> SelectedRows;
	const auto SelectRow = [&](const EFFECT_V2_RESOURCE_KIND eKind, const string& strResourceId) -> bool_t
	{
		const READ_KEY Key{Resource_KindKey(eKind), strResourceId};
		const auto Found = ReadRowsByKey.find(Key);

		// 판단 1. ReadRowsByKey의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Found == ReadRowsByKey.end())
		{
			strOutError = "Effect V2 Composition resource was not captured by catalog Reload: " + Key.first + "/" +
						  strResourceId + ". Reload before Save.";
			return false;
		}

		SelectedRows.emplace(Key, Found->second);
		return true;
	};
	set<string, std::less<>> VisitingGroups;
	set<string, std::less<>> ResolvedGroups;
	function<bool_t(const string&)> SelectGroup;
	SelectGroup = [&](const string& strGroupId) -> bool_t
	{
		if (ResolvedGroups.contains(strGroupId))
		{
			return true;
		}

		// 판단 2. VisitingGroups의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!VisitingGroups.emplace(strGroupId).second)
		{
			strOutError = "Effect V2 Composition resource read-set found a group cycle: " + strGroupId;
			return false;
		}

		// 판단 3. m_pSnapshot->Find_Group도 strGroupId를 사용하므로 먼저 SelectRow의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!SelectRow(EFFECT_V2_RESOURCE_KIND::GROUP, strGroupId))
		{
			return false;
		}

		const EFFECT_V2_GROUP* const pGroup = m_pSnapshot->Find_Group(strGroupId);

		// 판단 4. pGroup의 멤버 Children에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pGroup)
		{
			strOutError = "Effect V2 Composition resource read-set cannot resolve group: " + strGroupId;
			return false;
		}

		for (const EFFECT_V2_GROUP_CHILD& Child : pGroup->Children)
		{
			if (EFFECT_V2_RESOURCE_KIND::GROUP == Child.eResourceKind)
			{
				if (!SelectGroup(Child.strResourceId))
				{
					return false;
				}
			}
			else if (!SelectRow(EFFECT_V2_RESOURCE_KIND::LEAF, Child.strResourceId))
			{
				return false;
			}
		}

		VisitingGroups.erase(strGroupId);
		ResolvedGroups.emplace(strGroupId);
		return true;
	};

	for (const EFFECT_V2_BINDING& Binding : m_pSnapshot->m_BossValtanBindings)
	{
		if (EFFECT_V2_RESOURCE_KIND::GROUP == Binding.eResourceKind)
		{
			if (!SelectGroup(Binding.strResourceId))
			{
				return false;
			}
		}
		else if (!SelectRow(EFFECT_V2_RESOURCE_KIND::LEAF, Binding.strResourceId))
		{
			return false;
		}
	}

	if (SelectedRows.size() > 8192u)
	{
		return Fail(strOutError, "Effect V2 Composition resource read-set exceeds 8192 resources.");
	}

	ostringstream CanonicalIdentity;
	CanonicalIdentity << "{\"archetypeId\":\"" << BOSS_VALTAN_ARCHETYPE_ID << "\",\"resources\":[";
	bool_t bFirstReadRow = true;

	for (const auto& [Key, pRow] : SelectedRows)
	{
		if (!bFirstReadRow)
		{
			CanonicalIdentity << ',';
		}

		bFirstReadRow = false;
		CanonicalIdentity << "{\"id\":\"" << pRow->strResourceId << "\",\"kind\":\"" << Key.first << "\",\"path\":\""
						  << pRow->strRepositoryPath << "\",\"sha256\":\"" << pRow->strSha256 << "\"}";
	}

	CanonicalIdentity << "]}";
	string strReadSetHash;

	if (!Calculate_Sha256LowerHex(CanonicalIdentity.str(), strReadSetHash))
	{
		return Fail(strOutError, "Effect V2 Composition resource read-set identity could not be hashed.");
	}

	ostringstream ReadSetDocument;
	ReadSetDocument << "{\n  \"schema\": \"" << READ_SET_SCHEMA << "\",\n  \"formatVersion\": 1,\n  \"archetypeId\": \""
					<< BOSS_VALTAN_ARCHETYPE_ID << "\",\n  \"resources\": [\n";
	size_t iReadRow = 0u;

	for (const auto& [Key, pRow] : SelectedRows)
	{
		ReadSetDocument << "    { \"kind\": \"" << Key.first << "\", \"id\": \"" << pRow->strResourceId
						<< "\", \"path\": \"" << pRow->strRepositoryPath << "\", \"sha256\": \"" << pRow->strSha256
						<< "\" }" << (++iReadRow < SelectedRows.size() ? ",\n" : "\n");
	}

	ReadSetDocument << "  ],\n  \"readSetHash\": \"" << strReadSetHash << "\"\n}\n";

	strOutBaselineBytes = m_strBossValtanBindingDraftBaselineBytes;
	strOutCandidateBytes = Candidate;
	strOutResourceReadSetBytes = ReadSetDocument.str();
	iOutDraftRevision = m_pSnapshot->Get_Revision();
	bOutDirty = true;
	strOutError = "Prepared the Effect V2 binding draft for the Composition Save transaction.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Accept_PendingSaveOwners(ValtanActionWorkbench_Publish.cpp)
// false 값을 m_bBossValtanBindingDraftDirty에 기록한다. 입력 strOutError와 DiskBindings, bDiskComplete를 Stage_BossValtanBindings에 전달한다.
bool_t CEffectV2Catalog::Accept_BossValtanBindingDraftSave(
	const uint64_t iExpectedDraftRevision, const string& strExpectedCandidateBytes, string& strOutError)
{
	const lock_guard Lock(m_SnapshotMutex);

	if (!m_bBossValtanBindingDraftDirty || nullptr == m_pSnapshot ||
		m_pSnapshot->Get_Revision() != iExpectedDraftRevision ||
		CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, m_pSnapshot->m_BossValtanBindings) !=
			strExpectedCandidateBytes)
	{
		return Fail(strOutError, "Effect V2 binding draft changed while the Composition Save transaction was running.");
	}

	vector<EFFECT_V2_BINDING> DiskBindings;
	vector<string> DiskDiagnostics;
	bool_t bDiskComplete = true;

	if (!Stage_BossValtanBindings(DiskBindings, bDiskComplete, DiskDiagnostics, strOutError) || !bDiskComplete ||
		CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, DiskBindings) != strExpectedCandidateBytes)
	{
		return Fail(
			strOutError,
			"The Composition transaction completed, but the Effect V2 owner did not reopen as the exact committed draft.");
	}

	m_strBossValtanBindingDraftBaselineBytes.clear();
	m_bBossValtanBindingDraftDirty = false;
	CEffectV2Runtime::Invalidate_Caches();
	strOutError = "Effect V2 binding draft committed and reopened.";

	return true;
}

// m_bBossValtanBindingDraftDirty 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
bool_t CEffectV2Catalog::Has_BossValtanBindingDraft() const
{
	const lock_guard Lock(m_SnapshotMutex);

	return m_bBossValtanBindingDraftDirty;
}

// m_pSnapshot 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
shared_ptr<const Client::EFFECT_V2_CATALOG_SNAPSHOT> CEffectV2Catalog::Get_Snapshot() const
{
	const lock_guard Lock(m_SnapshotMutex);

	return m_pSnapshot;
}

// pSnapshot가 유효한 경우 pSnapshot->Get_Revision()를 반환한다. 그 밖에는 0u를 반환한다.
uint64_t CEffectV2Catalog::Get_Revision() const
{
	const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot = Get_Snapshot();

	return nullptr != pSnapshot ? pSnapshot->Get_Revision() : 0u;
}

// pCandidate의 내용을 m_pSnapshot로 이동해 보관한다. 입력 strOutError와 DiskDocuments, DiskDiagnostics를 Stage_Documents에 전달한다.
bool_t CEffectV2Catalog::Commit_BossValtanBindingsLocked(
	vector<EFFECT_V2_BINDING> CandidateBindings, const char* pOperation, string& strOutError)
{
	if (nullptr == m_pSnapshot || !m_pSnapshot->Is_Ready())
	{
		return Fail(strOutError, "Reload the Effect V2 catalog before mutating a binding.");
	}

	if (!m_pSnapshot->Can_MutateBossValtanBindings())
	{
		return Fail(
			strOutError,
			"The snapshot did not admit one complete formatVersion 2 bindings "
			"owner. Reload and repair the source before saving.");
	}

	if ((numeric_limits<uint64_t>::max)() == m_pSnapshot->Get_Revision())
	{
		return Fail(strOutError, "Effect V2 catalog revision is exhausted.");
	}

	auto pCandidate = std::make_shared<EFFECT_V2_CATALOG_SNAPSHOT>();
	pCandidate->m_Documents = m_pSnapshot->m_Documents;
	pCandidate->m_Groups = m_pSnapshot->m_Groups;
	pCandidate->m_BossValtanBindings = std::move(CandidateBindings);
	pCandidate->m_ResourceReadRows = m_pSnapshot->m_ResourceReadRows;
	pCandidate->m_Diagnostics = m_pSnapshot->m_Diagnostics;
	pCandidate->m_bBossValtanBindingsComplete = true;

	if (!Cross_Validate(pCandidate->m_Documents, pCandidate->m_Groups, pCandidate->m_BossValtanBindings, strOutError) ||
		!Validate_NoLeafGroupClockOverlap(pCandidate->m_Groups, pCandidate->m_BossValtanBindings, strOutError))
	{
		return false;
	}

	const string strSerialized =
		CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, pCandidate->m_BossValtanBindings);
	vector<EFFECT_V2_BINDING> ParsedBindings;

	if (!CEffectV2Document::Parse_Bindings(strSerialized, BOSS_VALTAN_ARCHETYPE_ID, ParsedBindings, strOutError) ||
		!Cross_Validate(pCandidate->m_Documents, pCandidate->m_Groups, ParsedBindings, strOutError) ||
		!Validate_NoLeafGroupClockOverlap(pCandidate->m_Groups, ParsedBindings, strOutError))
	{
		strOutError = "Effect V2 binding self-validation failed: " + strOutError;
		return false;
	}

	pCandidate->m_BossValtanBindings = std::move(ParsedBindings);
	pCandidate->m_iRevision = m_pSnapshot->Get_Revision() + 1u;

	const string strSuccess = "Staged Effect V2 binding " + string(nullptr != pOperation ? pOperation : "mutation") +
							  " in the Composition draft. Use Save to commit every owner together.";
	vector<EFFECT_V2_DOCUMENT> DiskDocuments;
	vector<EFFECT_V2_GROUP> DiskGroups;
	vector<EFFECT_V2_BINDING> DiskBindings;
	vector<string> DiskDiagnostics;
	bool_t bDiskBindingsComplete = true;
	string strDiskSourceBytes;

	// 판단 1-1. 저장 직전에 디스크의 문서·그룹·바인딩과 교차 참조를 다시 읽는다.
	// 최신 검증 대상을 재구성할 수 없으면 오류를 돌려 기존 저장본을 보호한다.
	if (!Stage_Documents(DiskDocuments, DiskDiagnostics, strOutError) ||
		!Stage_Groups(DiskGroups, DiskDiagnostics, strOutError) ||
		!Stage_BossValtanBindings(
			DiskBindings,
			bDiskBindingsComplete,
			DiskDiagnostics,
			strOutError,
			&strDiskSourceBytes) ||
		!Isolate_InvalidCrossReferences(
			DiskDocuments,
			DiskGroups,
			DiskBindings,
			bDiskBindingsComplete,
			DiskDiagnostics,
			strOutError))
	{
		strOutError = "Effect V2 validation read-set could not be re-read before save: " + strOutError;
		return false;
	}

	if (!bDiskBindingsComplete)
	{
		return Fail(
			strOutError,
			"Effect V2 bindings changed to an incomplete formatVersion 2 owner; "
			"reload and repair the source before saving.");
	}

	const string strDiskBaseline = CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, DiskBindings);
	const bool_t bBindingBaselineMatches =
		m_bBossValtanBindingDraftDirty
			? strDiskSourceBytes == m_strBossValtanBindingDraftBaselineBytes
			: strDiskBaseline ==
				  CEffectV2Document::Serialize_Bindings(BOSS_VALTAN_ARCHETYPE_ID, m_pSnapshot->m_BossValtanBindings);

	// 판단 1. 발탄 바인딩을 바꾸는 동안 디스크에서 원본이 달라졌는지 확인한다. 처음 편집할 때와 후속 초안 편집의 기준 바이트를 구분해 다른 저장본을 덮어쓰지 않는다.
	if (!Matches_DocumentBaseline(DiskDocuments, m_pSnapshot->m_Documents) ||
		!Matches_GroupBaseline(DiskGroups, m_pSnapshot->m_Groups) || !bBindingBaselineMatches)
	{
		return Fail(strOutError, "Effect V2 catalog source changed; reload before saving.");
	}

	if (!Cross_Validate(DiskDocuments, DiskGroups, pCandidate->m_BossValtanBindings, strOutError) ||
		!Validate_NoLeafGroupClockOverlap(DiskGroups, pCandidate->m_BossValtanBindings, strOutError))
	{
		strOutError = "Effect V2 candidate no longer validates against the current read-set: " + strOutError;
		return false;
	}

	m_pSnapshot = std::move(pCandidate);

	if (!m_bBossValtanBindingDraftDirty)
	{
		m_strBossValtanBindingDraftBaselineBytes = std::move(strDiskSourceBytes);
	}

	m_bBossValtanBindingDraftDirty = true;
	CEffectV2Runtime::Invalidate_Caches();
	strOutError = strSuccess;

	return true;
}

// 호출 위치 · CEffectV2Catalog::Stage_AppendBossValtanStageBinding
// std::move(CandidateBindings), pOperation, strOutError를 Commit_BossValtanBindingsLocked에 넘긴다.
bool_t CEffectV2Catalog::Mutate_BossValtanStageBinding(
	const EFFECT_V2_STAGE_BINDING_KEY& SourceKey,
	const uint32_t iTargetStartMs,
	const BOSS_VALTAN_BINDING_MUTATION eMutation,
	string& strOutError)
{
	if (BOSS_VALTAN_BINDING_MUTATION::APPEND_BINDING == eMutation)
	{
		// 판단 1. Validate_StageBindingIdentity도 SourceKey를 사용하므로 먼저 Validate_StageBindingAppendRequest의 결과를
		// 확인한다. 이 경우에는 false를 반환한다.
		if (!Validate_StageBindingAppendRequest(SourceKey, strOutError))
		{
			return false;
		}
	}
	else if (!Validate_StageBindingIdentity(SourceKey, strOutError))
	{
		return false;
	}

	if (iTargetStartMs > MAX_BINDING_MS)
	{
		return Fail(strOutError, "Effect V2 mutation target startMs exceeds the ten-minute authoring limit.");
	}

	try
	{
		const lock_guard Lock(m_SnapshotMutex);

		if (nullptr == m_pSnapshot || !m_pSnapshot->Is_Ready())
		{
			return Fail(strOutError, "Reload the Effect V2 catalog before mutating a binding.");
		}

		vector<EFFECT_V2_BINDING> CandidateBindings = m_pSnapshot->m_BossValtanBindings;
		const char* pOperation = "mutation";

		switch (eMutation)
		{
		case BOSS_VALTAN_BINDING_MUTATION::APPEND_BINDING:
		{
			if (SourceKey.bGroup)
			{
				if (nullptr == m_pSnapshot->Find_Group(SourceKey.strResourceId))
				{
					return Fail(
						strOutError,
						"Effect V2 append group is not in the admitted catalog: " + SourceKey.strResourceId);
				}
			}
			else if (nullptr == m_pSnapshot->Find_Document(SourceKey.strResourceId))
			{
				return Fail(
					strOutError,
					"Effect V2 append leaf is not in the admitted catalog: " + SourceKey.strResourceId);
			}

			EFFECT_V2_BINDING Binding;
			Binding.eResourceKind = SourceKey.bGroup ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF;
			Binding.strResourceId = SourceKey.strResourceId;
			Binding.strPatternId = SourceKey.strPatternId;
			Binding.strStageId = SourceKey.strStageId;
			Binding.strActionId = SourceKey.strActionId;
			Binding.eClockBasis = EFFECT_V2_CLOCK_BASIS::STAGE;
			Binding.strClipOccurrenceId.clear();
			Binding.iStartMs = SourceKey.iStartMs;
			Binding.eRepeatPolicy = EFFECT_V2_REPEAT_POLICY::ONCE;
			Binding.strAnchorSlotId = "b_effectroot";
			Binding.eFollowPolicy = EFFECT_V2_FOLLOW_POLICY::SNAPSHOT_AT_START;
			Binding.eRotationBasis = EFFECT_V2_ROTATION_BASIS::TARGET_YAW;
			Binding.LocalTransform = {};
			Binding.eStopPolicy = EFFECT_V2_STOP_POLICY::NATURAL;
			Binding.strBindingId = Generate_StableBindingId(CandidateBindings, Binding);

			if (Binding.strBindingId.empty())
			{
				return Fail(strOutError, "Effect V2 append could not allocate a unique stable bindingId.");
			}

			CandidateBindings.push_back(std::move(Binding));
			pOperation = "append";
			break;
		}
		case BOSS_VALTAN_BINDING_MUTATION::REMOVE_BINDING:
		{
			size_t iSourceIndex = 0u;

			if (!Resolve_UniqueStageBindingIndex(CandidateBindings, SourceKey, iSourceIndex, strOutError))
			{
				return false;
			}

			CandidateBindings.erase(CandidateBindings.begin() + iSourceIndex);
			pOperation = "remove";
			break;
		}
		case BOSS_VALTAN_BINDING_MUTATION::DUPLICATE_BINDING:
		case BOSS_VALTAN_BINDING_MUTATION::UPDATE_BINDING_START:
		{
			size_t iSourceIndex = 0u;

			if (!Resolve_UniqueStageBindingIndex(CandidateBindings, SourceKey, iSourceIndex, strOutError))
			{
				return false;
			}

			if (CandidateBindings[iSourceIndex].iStartMs == iTargetStartMs)
			{
				return Fail(strOutError, "Effect V2 mutation requires a different typed clock.");
			}

			if (BOSS_VALTAN_BINDING_MUTATION::DUPLICATE_BINDING == eMutation)
			{
				EFFECT_V2_BINDING Duplicate = CandidateBindings[iSourceIndex];
				Duplicate.iStartMs = iTargetStartMs;
				Duplicate.strBindingId = Generate_StableBindingId(CandidateBindings, Duplicate);

				if (Duplicate.strBindingId.empty())
				{
					return Fail(strOutError, "Effect V2 duplicate could not allocate a unique stable bindingId.");
				}

				CandidateBindings.push_back(std::move(Duplicate));
				pOperation = "duplicate";
			}
			else
			{
				CandidateBindings[iSourceIndex].iStartMs = iTargetStartMs;
				pOperation = "update start";
			}

			break;
		}
		default:
			return Fail(strOutError, "Effect V2 mutation rejected an unknown typed operation.");
		}

		if (BOSS_VALTAN_BINDING_MUTATION::REMOVE_BINDING != eMutation &&
			!Validate_NoLeafGroupClockOverlap(m_pSnapshot->m_Groups, CandidateBindings, strOutError))
		{
			return false;
		}

		return Commit_BossValtanBindingsLocked(std::move(CandidateBindings), pOperation, strOutError);
	}
	catch (const exception& Exception)
	{
		return Fail(strOutError, "Effect V2 binding mutation failed before commit: " + string(Exception.what()));
	}
	catch (...)
	{
		return Fail(strOutError, "Effect V2 binding mutation failed before commit.");
	}
}
// 읽기 전용 빈 스냅샷을 먼저 설치해 V2 카탈로그의 첫 조회에도 유효한 스냅샷을 제공한다.
CEffectV2Catalog::CEffectV2Catalog() : m_pSnapshot(std::make_shared<const EFFECT_V2_CATALOG_SNAPSHOT>())
{
}
NS_END
