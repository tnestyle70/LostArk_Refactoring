#include "NetworkPresentationFiles.h"
#include "Client_StdDefines.h"
#include "CharacterSelectionState.h"
#include "DataJson.h"
#include "PlayerSkillCatalog.h"
#include "CombatHUDViewModel.h"
#include "LevelTransitionService.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternTree.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

#include <cwctype>

using namespace LostArk::Shared;

NS_BEGIN(Client::NetworkPresentationFiles)

#ifdef _DEBUG

constexpr uint64_t MAX_PRESENTATION_ALIAS_ARTIFACT_BYTES = 64ull * 1024ull * 1024ull;

// 호출 위치 · NetworkPresentationFiles::ValidateCurrentCandidatePresentationGeneration
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool IsLowerSha256(const string& value)
{
	return value.size() == LostArk::Shared::GAMEPLAY_DATA_REVISION_HEX_BYTES &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const char character)
			   {
				   return ('0' <= character && character <= '9') || ('a' <= character && character <= 'f');
			   });
}

// 호출 위치 · NetworkPresentationFiles::ValidateCurrentCandidatePresentationGeneration
// 루트와 후보 경로를 정규화한 뒤 경로 구성 요소를 대조해 후보가 루트의 하위 파일인지 판정한다.
bool IsDescendantPath(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
	error_code error;
	const std::filesystem::path canonicalRoot = std::filesystem::weakly_canonical(root, error);

	if (error || canonicalRoot.empty())
	{
		return false;
	}

	error.clear();

	const std::filesystem::path canonicalCandidate = std::filesystem::weakly_canonical(candidate, error);

	if (error || canonicalCandidate.empty())
	{
		return false;
	}

	auto rootPart = canonicalRoot.begin();
	auto candidatePart = canonicalCandidate.begin();

	for (; rootPart != canonicalRoot.end(); ++rootPart, ++candidatePart)
	{
		// 판단 1. canonicalCandidate의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (candidatePart == canonicalCandidate.end())
		{
			return false;
		}

		wstring left = rootPart->native();
		wstring right = candidatePart->native();
		std::transform(left.begin(), left.end(), left.begin(), ::towlower);
		std::transform(right.begin(), right.end(), right.begin(), ::towlower);

		if (left != right)
		{
			return false;
		}
	}

	return candidatePart != canonicalCandidate.end();
}

// 호출 위치 · NetworkPresentationFiles::ValidateCurrentCandidatePresentationGeneration
// 입력 path로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 text로 옮긴다.
bool ReadBoundedText(const std::filesystem::path& path, const uint64_t maximumBytes, string& text, string& status)
{
	error_code error;
	const uint64_t bytes = std::filesystem::file_size(path, error);

	// 판단 1. 문서 크기는 읽기 버퍼의 할당량이면서 streamsize로 전달할 바이트 수다. 파일 조회 실패, 빈 파일, 두 상한 중 하나를 넘는 파일을 할당 전에 거른다.
	if (error || 0u == bytes || bytes > maximumBytes ||
		bytes > static_cast<uint64_t>((numeric_limits<std::streamsize>::max)()))
	{
		status = "Presentation alias document size is invalid: " + path.string();
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Presentation alias document is missing: " + path.string();
		return false;
	}

	string staged(static_cast<size_t>(bytes), '\0');
	input.read(staged.data(), static_cast<std::streamsize>(staged.size()));

	// 판단 2. 크기 조회 후 실제 읽기 전에 파일이 달라질 수 있다. 요청한 길이를 모두 읽었을 때만 임시 버퍼를 호출자의 text로 옮긴다.
	if (!input || input.gcount() != static_cast<std::streamsize>(staged.size()))
	{
		status = "Presentation alias document read was incomplete: " + path.string();
		return false;
	}

	text = std::move(staged);

	return true;
}

// 호출 위치 · NetworkPresentationFiles::ValidateCurrentCandidatePresentationGeneration
// 입력 바이트를 Windows 암호 공급자에 넘겨 SHA-256 값을 누적한다. BCryptFinishHash로 최종 다이제스트를 얻는다.
bool HashFileSha256(const std::filesystem::path& path, string& sha256, uint64_t& byteCount, string& status)
{
	error_code error;
	const uint64_t fileBytes = std::filesystem::file_size(path, error);

	// 판단 1. 파일 크기가 허용 범위 안에 있는지 먼저 검사해 해시 검증에 읽을 수 있는 입력량을 제한한다.
	if (error || fileBytes > MAX_PRESENTATION_ALIAS_ARTIFACT_BYTES)
	{
		status = "Presentation alias artifact size is invalid: " + path.string();
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Presentation alias artifact is missing: " + path.string();
		return false;
	}

	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	DWORD objectBytes = 0u;
	DWORD hashBytes = 0u;
	DWORD written = 0u;
	vector<unsigned char> hashObject;
	LostArk::Shared::GameplayDataRevision digest{};
	bool succeeded = false;

	// 허용 조건 1. SHA-256 공급자를 열고 상태 버퍼 크기와 결과 해시 길이를 조회한다.
	// 허용 조건 2. 공급자가 보고한 결과 크기가 리비전 저장 공간과 일치해야 파일 해시 계산을 시작한다.
	if (0 <= BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_OBJECT_LENGTH,
				 reinterpret_cast<PUCHAR>(&objectBytes),
				 sizeof(objectBytes),
				 &written,
				 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_HASH_LENGTH,
				 reinterpret_cast<PUCHAR>(&hashBytes),
				 sizeof(hashBytes),
				 &written,
				 0u) &&
		hashBytes == digest.Bytes.size())
	{
		hashObject.resize(objectBytes);

		if (0 <= BCryptCreateHash(algorithm, &hash, hashObject.data(), objectBytes, nullptr, 0u, 0u))
		{
			array<char, 64u * 1024u> buffer{};
			uint64_t consumed = 0u;

			while (input)
			{
				input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));

				const std::streamsize count = input.gcount();

				if (count > 0 &&
					0 > BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(count), 0u))
				{
					break;
				}

				consumed += static_cast<uint64_t>(count);
			}

			// 판단 2. 기대 바이트 수만큼 읽고 EOF에 도달해야 파일 전체의 해시다. 중간 읽기나 BCrypt 실패로 얻은 부분 결과는 게시 리비전으로 내보내지 않는다.
			if (input.eof() && consumed == fileBytes &&
				0 <= BCryptFinishHash(hash, digest.Bytes.data(), hashBytes, 0u) && digest.Is_Valid())
			{
				succeeded = true;
				byteCount = consumed;
				sha256 = LostArk::Shared::Format_GameplayDataRevision(digest);
			}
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

	if (!succeeded)
	{
		status = "Could not hash presentation alias artifact: " + path.string();
	}

	return succeeded;
}

#endif

// 대표 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Compute_KoukuDraftRowsRevision
// 입력 바이트를 Windows 암호 공급자에 넘겨 SHA-256 값을 누적한다. BCryptFinishHash로 최종 다이제스트를 얻는다.
bool HashBytesSha256(const string_view bytes, string& sha256)
{
	if (bytes.empty() || bytes.size() > static_cast<size_t>((numeric_limits<ULONG>::max)()))
	{
		return false;
	}

	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	DWORD objectBytes = 0u;
	DWORD hashBytes = 0u;
	DWORD written = 0u;
	vector<unsigned char> hashObject;
	LostArk::Shared::GameplayDataRevision digest{};
	bool succeeded = false;

	// 판단 1. BCrypt가 요구하는 상태 버퍼 크기를 조회하고 SHA-256 결과 길이가 리비전의 저장 공간과 일치하는지 확인한 뒤 해시를 생성한다.
	// 허용 조건 1. 파일 대신 메모리를 입력으로 쓰더라도 해시 공급자의 속성과 결과 길이는 검증해야 한다.
	// 허용 조건 2. 리비전 바이트 수와 일치할 때만 상태 버퍼를 할당하고 계산한다.
	if (0 <= BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_OBJECT_LENGTH,
				 reinterpret_cast<PUCHAR>(&objectBytes),
				 sizeof(objectBytes),
				 &written,
				 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_HASH_LENGTH,
				 reinterpret_cast<PUCHAR>(&hashBytes),
				 sizeof(hashBytes),
				 &written,
				 0u) &&
		hashBytes == digest.Bytes.size())
	{
		hashObject.resize(objectBytes);

		// 허용 조건 1. 해시 객체 생성·본문 입력·해시 종료가 순서대로 성공해야 한다.
		// 허용 조건 2. 완성한 다이제스트가 리비전으로 유효한 경우에만 문자열을 내보내고 성공을 기록한다.
		if (0 <= BCryptCreateHash(algorithm, &hash, hashObject.data(), objectBytes, nullptr, 0u, 0u) &&
			0 <= BCryptHashData(
					 hash,
					 reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
					 static_cast<ULONG>(bytes.size()),
					 0u) &&
			0 <= BCryptFinishHash(hash, digest.Bytes.data(), hashBytes, 0u) && digest.Is_Valid())
		{
			sha256 = LostArk::Shared::Format_GameplayDataRevision(digest);
			succeeded = true;
		}
	}

	// 판단 2. 알고리즘 공급자와 해시 핸들은 서로 다른 단계에서 생긴다. 중간 실패에도 실제로 얻은 핸들만 역순으로 반환한다.
	if (nullptr != hash)
	{
		BCryptDestroyHash(hash);
	}

	if (nullptr != algorithm)
	{
		BCryptCloseAlgorithmProvider(algorithm, 0u);
	}

	return succeeded;
}

#ifdef _DEBUG
// 호출 위치 · NetworkPresentationFiles::ManifestMatchesRevisionIdentity
bool JsonValuesEqual(const Client::DATA_JSON_VALUE& left, const Client::DATA_JSON_VALUE& right)
{
	using Client::DATA_JSON_TYPE;

	// 판단 1. 비교할 두 값의 형식이 같아야 같은 접근자로 내용을 읽을 수 있다. null과 빈 문자열도 여기서 구별된다.
	if (left.Get_Type() != right.Get_Type())
	{
		return false;
	}

	switch (left.Get_Type())
	{
	case DATA_JSON_TYPE::NULL_VALUE:
		return true;
	case DATA_JSON_TYPE::BOOLEAN:
		return left.Get_Boolean() == right.Get_Boolean();
	// 판단 2. 숫자 값이 같아도 정수 토큰과 소수 토큰은 게시 문서에서 서로 다르게 기록될 수 있어 토큰 형식까지 비교한다.
	case DATA_JSON_TYPE::NUMBER:
		return left.Get_Number() == right.Get_Number() &&
			   left.Was_FloatingPointToken() == right.Was_FloatingPointToken();
	case DATA_JSON_TYPE::STRING:
		return left.Get_String() == right.Get_String();
	case DATA_JSON_TYPE::ARRAY:
	{
		const auto& leftArray = left.Get_Array();
		const auto& rightArray = right.Get_Array();

		// 판단 3. 배열은 위치가 의미를 가진다. 원소 수와 같은 위치의 값이 차례로 일치해야 한다.
		if (leftArray.size() != rightArray.size())
		{
			return false;
		}

		for (size_t index = 0u; index < leftArray.size(); ++index)
		{
			if (!JsonValuesEqual(leftArray[index], rightArray[index]))
			{
				return false;
			}
		}

		return true;
	}
	case DATA_JSON_TYPE::OBJECT:
	{
		const auto& leftObject = left.Get_Object();
		const auto& rightObject = right.Get_Object();

		// 판단 4. 객체는 키가 의미를 가진다. 크기가 같아도 서로 다른 키가 들어 있을 수 있어 오른쪽에서 키로 찾은 값을 비교한다.
		if (leftObject.size() != rightObject.size())
		{
			return false;
		}

		for (const auto& [key, value] : leftObject)
		{
			const auto found = rightObject.find(key);

			if (rightObject.end() == found || !JsonValuesEqual(value, found->second))
			{
				return false;
			}
		}

		return true;
	}
	default:
		return false;
	}
}

// 호출 위치 · NetworkPresentationFiles::ValidateCurrentCandidatePresentationGeneration
// 입력 JSON 값을 문자열 형식으로 읽는다.
bool ManifestMatchesRevisionIdentity(
	const Client::DATA_JSON_VALUE& manifest, const Client::DATA_JSON_VALUE& identity, const string& revisionHex)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 manifest의 JSON 형식을 먼저 확인한다.
	if (!manifest.Is_Object() || !identity.Is_Object() || manifest.Get_Object().size() != identity.Get_Object().size())
	{
		return false;
	}

	// 판단 2. manifest.Get_Object()에서 key에 대응하는 항목을 찾기 위해 [key, value]를 하나씩 대조한다.
	for (const auto& [key, value] : manifest.Get_Object())
	{
		const auto found = identity.Get_Object().find(key);

		if (identity.Get_Object().end() == found)
		{
			return false;
		}

		if ("revisionId" == key)
		{
			if (!value.Is_String() || value.Get_String() != revisionHex || !found->second.Is_String() ||
				!found->second.Get_String().empty())
			{
				return false;
			}

			continue;
		}

		if (!JsonValuesEqual(value, found->second))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · NetworkPresentationFiles::ValidateCurrentCandidatePresentationGeneration
// JSON 항목에서 숫자 값을 읽어 output에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool ReadExactUnsigned(const Client::DATA_JSON_VALUE& object, const char* field, uint64_t& output)
{
	const Client::DATA_JSON_VALUE* value = object.Find(field);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || value->Was_FloatingPointToken() ||
		!std::isfinite(value->Get_Number()) || value->Get_Number() < 0.0 ||
		std::floor(value->Get_Number()) != value->Get_Number() ||
		value->Get_Number() > static_cast<double>((numeric_limits<uint64_t>::max)()))
	{
		return false;
	}

	output = static_cast<uint64_t>(value->Get_Number());

	return true;
}

// 호출 위치 · NetworkPresentationFiles::ValidateCurrentCandidatePresentationGeneration
uint32_t PresentationLaneBit(const string& lane)
{
	using LostArk::Shared::GAMEPLAY_PRESENTATION_LANE;

	// 판단 1. "ANIMATION" == lane 조건이 맞는 경우 static_cast<std::uint32_t>( GAMEPLAY_PRESENTATION_LANE::ANIMATION)를 반환한다.
	if ("ANIMATION" == lane)
	{
		return static_cast<uint32_t>(GAMEPLAY_PRESENTATION_LANE::ANIMATION);
	}

	if ("EFFECT" == lane)
	{
		return static_cast<uint32_t>(GAMEPLAY_PRESENTATION_LANE::EFFECT);
	}

	if ("COMBAT_VISUAL" == lane)
	{
		return static_cast<uint32_t>(GAMEPLAY_PRESENTATION_LANE::COMBAT_VISUAL);
	}

	if ("CAMERA" == lane)
	{
		return static_cast<uint32_t>(GAMEPLAY_PRESENTATION_LANE::CAMERA);
	}

	if ("WORLD_EVENT_SET" == lane)
	{
		return static_cast<uint32_t>(GAMEPLAY_PRESENTATION_LANE::WORLD_EVENT_SET);
	}

	return 0u;
}

// staged의 내용을 output로 이동해 보관한다. admission.Validate_StillCurrent에 Diagnostic를 인자로 전달한다.
bool CapturePresentationArtifactBaseline(
	vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE>& output,
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
	string& status,
	Client::VALTAN_CANONICAL_READ_DIAGNOSTIC* const pOutDiagnostic)
{
	Client::CValtanPresentationGenerationReadAdmission admission;
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT stagedReceipt;
	Client::VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;

	// 판단 1. staged.reserve도 stagedReceipt를 사용하므로 먼저 Acquire_PackagedBaseline의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!admission.Acquire_PackagedBaseline(stagedReceipt, Diagnostic) || !admission.Validate_StillCurrent(Diagnostic))
	{
		status = Diagnostic.strStatus;

		if (nullptr != pOutDiagnostic)
		{
			*pOutDiagnostic = std::move(Diagnostic);
		}

		return false;
	}

	vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE> staged;
	staged.reserve(stagedReceipt.Artifacts.size());

	// 판단 2. staged에 넣을 값은 stagedReceipt.Artifacts의 각 항목에서 가져온다.
	for (const auto& artifact : stagedReceipt.Artifacts)
	{
		CNetworkManager::PRESENTATION_ARTIFACT_BASELINE row;
		row.strRelativePath = artifact.strRelativePath;
		row.strLane = artifact.strLane;
		row.strSha256 = LostArk::Shared::Format_GameplayDataRevision(artifact.Revision);
		row.iBytes = artifact.iBytes;
		staged.push_back(std::move(row));
	}

	output = std::move(staged);
	receipt = std::move(stagedReceipt);
	status = "Captured the current validated Client presentation sources.";

	// 판단 3. pOutDiagnostic의 참조를 얻은 경우에만 멤버 Clear에 접근한다.
	if (nullptr != pOutDiagnostic)
	{
		pOutDiagnostic->Clear();
		pOutDiagnostic->strStatus = status;
	}

	return true;
}

// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Preflight_PresentationCandidate
// manifestText를 JSON 값 manifest으로 해석한다. 결과의 "schema", "formatVersion", "revisionId" 필드를 확인한다.
bool ValidateCurrentCandidatePresentationGeneration(
	const LostArk::Shared::GameplayDataRevision& revision,
	const uint32_t requestedLaneMask,
	const LostArk::Shared::GameplayDataRevision& presentationGenerationId,
	const vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE>& baselineArtifacts,
	string& status)
{
	using Client::DATA_JSON_VALUE;

	if (!revision.Is_Valid() || 0u == requestedLaneMask ||
		0u != (requestedLaneMask & ~GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK))
	{
		status = "Saved presentation generation request lane mask is invalid.";
		return false;
	}

	const string revisionHex = Format_GameplayDataRevision(revision);
	const std::filesystem::path repositoryRoot = Client::CProjectDataRoot::Get().parent_path();

	const std::filesystem::path candidateRoot = repositoryRoot / L"Intermediate" / L"ValtanTuningCandidates";
	const std::filesystem::path revisionRoot = candidateRoot / L"revisions" / std::filesystem::path(revisionHex);
	const std::filesystem::path manifestPath = revisionRoot / L"revision-manifest.json";
	const std::filesystem::path identityPath = revisionRoot / L"revision-identity.json";

	if (!IsDescendantPath(candidateRoot, revisionRoot) || !IsDescendantPath(revisionRoot, manifestPath) ||
		!IsDescendantPath(revisionRoot, identityPath))
	{
		status = "Candidate revision path escaped its immutable root.";
		return false;
	}

	string manifestText;
	string identityText;

	// 판단 1. Client::CDataJson::Parse도 manifestText를 사용하므로 먼저 ReadBoundedText의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!ReadBoundedText(manifestPath, 2ull * 1024ull * 1024ull, manifestText, status) ||
		!ReadBoundedText(identityPath, 2ull * 1024ull * 1024ull, identityText, status))
	{
		return false;
	}

	string identitySha256;

	if (!HashBytesSha256(identityText, identitySha256) || identitySha256 != revisionHex)
	{
		status = "Candidate revision identity bytes do not match the announced revision.";
		return false;
	}

	DATA_JSON_VALUE manifest;
	DATA_JSON_VALUE identity;
	string parseError;

	if (!Client::CDataJson::Parse(manifestText, manifest, parseError) || !manifest.Is_Object() ||
		!Client::CDataJson::Parse(identityText, identity, parseError) || !identity.Is_Object())
	{
		status = "Candidate revision manifest/identity parse failed: " + parseError;
		return false;
	}

	if (!ManifestMatchesRevisionIdentity(manifest, identity, revisionHex))
	{
		status = "Candidate manifest differs from its hashed parent identity.";
		return false;
	}

	const DATA_JSON_VALUE* schema = manifest.Find("schema");
	const DATA_JSON_VALUE* formatVersion = manifest.Find("formatVersion");
	const DATA_JSON_VALUE* revisionId = manifest.Find("revisionId");
	const DATA_JSON_VALUE* compatibility = manifest.Find("clientPresentationCompatibility");

	// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == schema || !schema->Is_String() ||
		"lostark.valtan-tuning-revision-manifest" != schema->Get_String() || nullptr == formatVersion ||
		!formatVersion->Is_Number() || formatVersion->Was_FloatingPointToken() || 1.0 != formatVersion->Get_Number() ||
		nullptr == revisionId || !revisionId->Is_String() || revisionHex != revisionId->Get_String() ||
		nullptr == compatibility || !compatibility->Is_Object())
	{
		status = "Candidate revision manifest identity is invalid.";
		return false;
	}

	const DATA_JSON_VALUE* mode = compatibility->Find("mode");
	const DATA_JSON_VALUE* generation = compatibility->Find("presentationGenerationId");
	const DATA_JSON_VALUE* lanes = compatibility->Find("requiredLanes");
	const DATA_JSON_VALUE* artifacts = compatibility->Find("artifacts");

	if (nullptr == mode || !mode->Is_String() || "BYTE_IDENTICAL_TO_ACTIVE" != mode->Get_String() ||
		nullptr == generation || !generation->Is_String() || !IsLowerSha256(generation->Get_String()) ||
		nullptr == lanes || !lanes->Is_Array() || nullptr == artifacts || !artifacts->Is_Array())
	{
		status = "Candidate presentation compatibility contract is invalid.";
		return false;
	}

	const std::filesystem::path generationManifestPath =
		revisionRoot / "Runtime" / "Gameplay" / "ValtanPresentationGenerations" / (generation->Get_String() + ".json");
	string generationManifestSha;
	uint64_t generationManifestBytes = 0u;

	if (!IsDescendantPath(revisionRoot, generationManifestPath) ||
		!HashFileSha256(generationManifestPath, generationManifestSha, generationManifestBytes, status) ||
		generationManifestSha != generation->Get_String())
	{
		status = "Candidate presentation generation manifest is missing or has the wrong content identity.";
		return false;
	}

	uint32_t declaredLaneMask = 0u;

	// 판단 3. lanes->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& laneValue : lanes->Get_Array())
	{
		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 laneValue의 JSON 형식을 먼저 확인한다.
		if (!laneValue.Is_String())
		{
			status = "Candidate presentation lane is not a stable token.";
			return false;
		}

		const uint32_t bit = PresentationLaneBit(laneValue.Get_String());

		if (0u == bit || 0u != (declaredLaneMask & bit))
		{
			status = "Candidate presentation lane is unknown or duplicated.";
			return false;
		}

		declaredLaneMask |= bit;
	}

	if (GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK != declaredLaneMask || 0u != (requestedLaneMask & ~declaredLaneMask))
	{
		status = "Candidate does not declare every required presentation lane.";
		return false;
	}

	unordered_map<string, string> allowedArtifacts;

	for (const CNetworkManager::PRESENTATION_ARTIFACT_BASELINE& baseline : baselineArtifacts)
	{
		// 판단 4. allowedArtifacts의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!allowedArtifacts.emplace(baseline.strRelativePath, baseline.strLane).second)
		{
			status = "Current saved presentation artifact set is duplicated.";
			return false;
		}
	}

	unordered_map<string, const CNetworkManager::PRESENTATION_ARTIFACT_BASELINE*> baselineByPath;

	for (const CNetworkManager::PRESENTATION_ARTIFACT_BASELINE& baseline : baselineArtifacts)
	{
		const auto allowed = allowedArtifacts.find(baseline.strRelativePath);

		if (allowedArtifacts.end() == allowed || allowed->second != baseline.strLane ||
			!IsLowerSha256(baseline.strSha256) || baseline.iBytes > MAX_PRESENTATION_ALIAS_ARTIFACT_BYTES ||
			!baselineByPath.emplace(baseline.strRelativePath, &baseline).second)
		{
			status = "Current saved presentation artifact set is invalid.";
			return false;
		}
	}

	if (baselineByPath.size() != allowedArtifacts.size())
	{
		status = "Current saved presentation artifact set is incomplete.";
		return false;
	}

	unordered_set<string> admittedPaths;
	uint32_t artifactLaneMask = 0u;
	string firstCurrentMismatch = generation->Get_String() == Format_GameplayDataRevision(presentationGenerationId)
									  ? string{}
									  : string{"presentation generation M"};

	for (const DATA_JSON_VALUE& artifact : artifacts->Get_Array())
	{
		if (!artifact.Is_Object())
		{
			status = "Candidate presentation artifact row is invalid.";
			return false;
		}

		const DATA_JSON_VALUE* pathValue = artifact.Find("path");
		const DATA_JSON_VALUE* laneValue = artifact.Find("lane");
		const DATA_JSON_VALUE* shaValue = artifact.Find("sha256");
		const DATA_JSON_VALUE* sourceShaValue = artifact.Find("repositorySourceSha256");
		uint64_t declaredBytes = 0u;

		// 판단 5. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pathValue의 JSON 형식을 먼저 확인한다.
		if (nullptr == pathValue || !pathValue->Is_String() || nullptr == laneValue || !laneValue->Is_String() ||
			nullptr == shaValue || !shaValue->Is_String() || nullptr == sourceShaValue ||
			!sourceShaValue->Is_String() || !ReadExactUnsigned(artifact, "bytes", declaredBytes) ||
			declaredBytes > MAX_PRESENTATION_ALIAS_ARTIFACT_BYTES)
		{
			status = "Candidate presentation artifact fields are invalid.";
			return false;
		}

		const string relative = pathValue->Get_String();
		const auto allowed = allowedArtifacts.find(relative);

		if (allowedArtifacts.end() == allowed || allowed->second != laneValue->Get_String() ||
			!admittedPaths.insert(relative).second || !IsLowerSha256(shaValue->Get_String()) ||
			!IsLowerSha256(sourceShaValue->Get_String()) || shaValue->Get_String() != sourceShaValue->Get_String())
		{
			status = "Candidate presentation artifact identity is not allowlisted.";
			return false;
		}

		const std::filesystem::path relativePath = std::filesystem::path(relative);
		const std::filesystem::path candidatePath = revisionRoot / relativePath;

		if (!IsDescendantPath(revisionRoot, candidatePath) || !IsDescendantPath(repositoryRoot, candidatePath))
		{
			status = "Candidate presentation artifact path escaped its root.";
			return false;
		}

		string candidateSha;
		uint64_t candidateBytes = 0u;
		const auto baseline = baselineByPath.find(relative);

		if (!HashFileSha256(candidatePath, candidateSha, candidateBytes, status))
		{
			return false;
		}

		// 판단 6. baselineByPath의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (baselineByPath.end() == baseline || candidateBytes != declaredBytes ||
			candidateSha != shaValue->Get_String())
		{
			status = "Candidate presentation artifact bytes do not match its "
					 "immutable manifest: " +
					 relative + ".";
			return false;
		}

		if (baseline->second->iBytes != declaredBytes || baseline->second->strSha256 != sourceShaValue->Get_String())
		{
			if (firstCurrentMismatch.empty())
			{
				firstCurrentMismatch = relative;
			}
		}

		artifactLaneMask |= PresentationLaneBit(laneValue->Get_String());
	}

	if (admittedPaths.size() != allowedArtifacts.size() || artifactLaneMask != GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK)
	{
		status = "Candidate presentation compatibility artifact set is incomplete.";
		return false;
	}

	if (!firstCurrentMismatch.empty())
	{
		status = "The immutable candidate does not match the current saved typed "
				 "presentation generation at " +
				 firstCurrentMismatch + ".";
		return false;
	}

	status = "The immutable candidate exactly matches the current saved typed "
			 "presentation generation.";

	return true;
}

#else
// staged의 내용을 output로 이동해 보관한다. admission.Validate_StillCurrent에 Diagnostic를 인자로 전달한다.
bool CapturePresentationArtifactBaseline(
	vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE>& output,
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
	string& status,
	Client::VALTAN_CANONICAL_READ_DIAGNOSTIC* const pOutDiagnostic)
{
	Client::CValtanPresentationGenerationReadAdmission admission;
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT stagedReceipt;
	Client::VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;

	// 판단 1. staged.reserve도 stagedReceipt를 사용하므로 먼저 Acquire_PackagedBaseline의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!admission.Acquire_PackagedBaseline(stagedReceipt, Diagnostic) || !admission.Validate_StillCurrent(Diagnostic))
	{
		status = Diagnostic.strStatus;

		if (nullptr != pOutDiagnostic)
		{
			*pOutDiagnostic = std::move(Diagnostic);
		}

		return false;
	}

	vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE> staged;
	staged.reserve(stagedReceipt.Artifacts.size());

	// 판단 2. staged에 넣을 값은 stagedReceipt.Artifacts의 각 항목에서 가져온다.
	for (const auto& artifact : stagedReceipt.Artifacts)
	{
		CNetworkManager::PRESENTATION_ARTIFACT_BASELINE row;
		row.strRelativePath = artifact.strRelativePath;
		row.strLane = artifact.strLane;
		row.strSha256 = LostArk::Shared::Format_GameplayDataRevision(artifact.Revision);
		row.iBytes = artifact.iBytes;
		staged.push_back(std::move(row));
	}

	output = std::move(staged);
	receipt = std::move(stagedReceipt);
	status = "Captured the current validated Client presentation sources.";

	// 판단 3. pOutDiagnostic의 참조를 얻은 경우에만 멤버 Clear에 접근한다.
	if (nullptr != pOutDiagnostic)
	{
		pOutDiagnostic->Clear();
		pOutDiagnostic->strStatus = status;
	}

	return true;
}
#endif
NS_END
