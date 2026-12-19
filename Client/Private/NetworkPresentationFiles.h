#pragma once

#include "NetworkManager.h"
#include "Client_StdDefines.h"

// 패킷 소비자는 동일한 저장 세대와 파일 지문으로 입장·갱신 요청을 검증한다.
NS_BEGIN(Client::NetworkPresentationFiles)
inline constexpr uint64_t ENTRY_PRESENTATION_BASELINE_RETRY_MILLISECONDS = 250u;

// 대표 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Compute_KoukuDraftRowsRevision
bool HashBytesSha256(const string_view bytes, string& sha256);
// 대표 호출 위치 · NetworkManager_Session.cpp의 CNetworkManager::Handle_EnterAccepted (반환값을 hasPresentationArtifactBaseline에 저장)
bool CapturePresentationArtifactBaseline(
	vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE>& output,
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
	string& status,
	Client::VALTAN_CANONICAL_READ_DIAGNOSTIC* const pOutDiagnostic = nullptr);
#ifdef _DEBUG
// 대표 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Stage_ByteIdenticalPresentationAlias (revision에 prepare.CandidateRevision 전달)
bool ValidateCurrentCandidatePresentationGeneration(
	const LostArk::Shared::GameplayDataRevision& revision,
	const uint32_t requestedLaneMask,
	const LostArk::Shared::GameplayDataRevision& presentationGenerationId,
	const vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE>& baselineArtifacts,
	string& status);
#endif
NS_END
