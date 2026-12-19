#pragma once
#include "Client_StdDefines.h"

// 발탄 표현 문서 묶음의 revision·파일 hash와 읽기 잠금·최신성 확인 인터페이스를 선언한다.

#include "GameplayDataRevision.h"

NS_BEGIN(Client)

struct VALTAN_CANONICAL_READ_DIAGNOSTIC;

// Loading_BossValtanGeneration.cpp의 Load_Receipt에서 참조하는 자료형이다.
struct VALTAN_PRESENTATION_GENERATION_ARTIFACT_RECEIPT final
{
	// VALTAN_PRESENTATION_GENERATION_ARTIFACT_RECEIPT의 strRelativePath·strLane 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PRESENTATION_GENERATION_ARTIFACT_RECEIPT&) const = default;
	string strRelativePath;
	string strLane;
	LostArk::Shared::GameplayDataRevision Revision{};
	uint64_t iBytes = 0u;
};

/* Read-only transaction receipt for the existing typed Valtan Product
	   documents. It is deliberately not a second presentation owner: each
	   artifact remains owned and parsed by its established typed loader. */
// NetworkManager_Session.cpp의 CNetworkManager::Handle_EnterAccepted에서 지역 선언에 쓰고, Loading_BossValtanGeneration.cpp의 Load_Receipt에서 매개변수로 받는다.
struct VALTAN_PRESENTATION_GENERATION_RECEIPT final
{
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Copy_AdmittedPatternPresentationFrom
	bool Is_Valid() const;
	// VALTAN_PRESENTATION_GENERATION_RECEIPT의 ServerGameplayRevision·PresentationGenerationId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PRESENTATION_GENERATION_RECEIPT&) const = default;
	LostArk::Shared::GameplayDataRevision ServerGameplayRevision{};
	LostArk::Shared::GameplayDataRevision PresentationGenerationId{};
	vector<VALTAN_PRESENTATION_GENERATION_ARTIFACT_RECEIPT> Artifacts;
};

/* Holds canonical Valtan Product writer admission while pinning the current
	   typed source closure to one valid Server gameplay revision. The caller's
	   historical presentation receipt is not an equality gate. Callers stage
	   typed caches while this object lives, then call Validate_StillCurrent before
	   committing. */
class CValtanPresentationGenerationReadAdmission final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CValtanPresentationGenerationReadAdmission& operator=(const CValtanPresentationGenerationReadAdmission&) = delete;
	CValtanPresentationGenerationReadAdmission();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CValtanPresentationGenerationReadAdmission(const CValtanPresentationGenerationReadAdmission&) = delete;
	~CValtanPresentationGenerationReadAdmission();

	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Stage_ByteIdenticalPresentationAlias
	bool Acquire_PackagedBaseline(VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt, string& strOutStatus);
	// 대표 호출 위치 · Loading_BossValtanGeneration.cpp의 CValtanPresentationGenerationReadAdmission::Acquire_PackagedBaseline (반환값을 bAcquired에 저장)
	// Acquire_PackagedBaselineFromRoot에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Acquire_PackagedBaseline(
		VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt, VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	// Acquire_ReceiptFromRoot에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Acquire_Receipt(
		const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
		const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
		string& strOutStatus);
	/* Network generation activation uses the exact receipt retained at
		   PREPARE. Unlike the ordinary authoring reload above, this rejects a
		   physical closure that changed after that generation was staged. */
	// 호출 위치 · ValtanPresentationGenerationAdmissionContractTests.cpp의 Run_ValtanPresentationGenerationAdmissionContractTests (ExpectedServerRevision에 receipt.ServerGameplayRevision 전달)
	// Acquire_ExactReceiptFromRoot에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Acquire_ExactReceipt(
		const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
		const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
		string& strOutStatus);

	/* Explicit-root overloads exist only for deterministic native oracles. */
	// 대표 호출 위치 · Loading_BossValtanGeneration.cpp의 CValtanPresentationGenerationReadAdmission::Acquire_ReceiptFromRoot
	bool Acquire_PackagedBaselineFromRoot(
		const std::filesystem::path& RepositoryRoot,
		VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt,
		string& strOutStatus);
	// 대표 호출 위치 · Loading_BossValtanGeneration.cpp의 CValtanPresentationGenerationReadAdmission::Acquire_PackagedBaseline
	bool Acquire_PackagedBaselineFromRoot(
		const std::filesystem::path& RepositoryRoot,
		VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt,
		VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic);
	// 대표 호출 위치 · Loading_BossValtanGeneration.cpp의 CValtanPresentationGenerationReadAdmission::Acquire_Receipt
	bool Acquire_ReceiptFromRoot(
		const std::filesystem::path& RepositoryRoot,
		const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
		const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
		string& strOutStatus);
	// 대표 호출 위치 · Loading_BossValtanGeneration.cpp의 CValtanPresentationGenerationReadAdmission::Acquire_ExactReceipt
	bool Acquire_ExactReceiptFromRoot(
		const std::filesystem::path& RepositoryRoot,
		const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
		const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
		string& strOutStatus);

	// 대표 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Commit_StagedPresentationAlias
	bool Validate_StillCurrent(string& strOutStatus) const;
	// 대표 호출 위치 · Loading_BossValtanGeneration.cpp의 CValtanPresentationGenerationReadAdmission::Validate_StillCurrent (반환값을 bCurrent에 저장)
	bool Validate_StillCurrent(VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic) const;
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	bool Try_Get_CurrentReceipt(VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt) const;
	bool Is_Acquired() const;

private:
	struct STATE;
	unique_ptr<STATE> m_pState;

};
NS_END
