#pragma once

#include "Server_Defines.h"
#include "ClientSession.h"
#include "GameplayCatalog.h"

NS_BEGIN(LostArk::Server)
struct RUNTIME_ACTIVE_GAMEPLAY_GENERATION;
NS_END

// 시작·승인·진단을 연결하는 파일 연산이다. 아래 함수는 세션 map이나 방을 소유하지 않는다.
NS_BEGIN(LostArk::Server::ServerGameplayFile)

using LostArk::Shared::GameplayDataRevision;
inline constexpr std::wstring_view RUNTIME_ACTIVE_POINTER_NAME = L"active-generation.json";

std::filesystem::path Resolve_ServerSessionDiagnosticPath();

bool Append_BoundedRoomPerformanceDiagnostic(const std::filesystem::path& path, const std::string_view line) noexcept;

std::string Build_ServerSessionDiagnosticJson(
	const LostArk::Server::SESSION_ID sessionId,
	const LostArk::Server::CLIENT_SESSION_PEER_ENDPOINT& peer,
	const LostArk::Server::CLIENT_SESSION_CLOSE_DIAGNOSTIC& diagnostic,
	const LostArk::Shared::WORLD_ID worldId,
	const LostArk::Shared::PLAYER_ID playerId,
	const bool wasBound,
	const bool leaveEnqueued,
	const LostArk::Server::CLIENT_SESSION_OUTBOUND_METRICS& metrics);

bool Hash_BytesSha256(const std::span<const uint8_t> bytes, GameplayDataRevision& revision);

bool Hash_FileSha256(const std::filesystem::path& path, GameplayDataRevision& revision, std::string& status);

std::filesystem::path Resolve_RepositoryRoot();

std::filesystem::path Resolve_RuntimeGameplayBootstrap();

bool Build_NonValtanGameplayRevisionBytes(
	const std::string_view content, GameplayDataRevision& revision, std::string& status);

bool Build_NonValtanGameplayRevision(
	const std::filesystem::path& path, GameplayDataRevision& revision, std::string& status);

bool Admit_ValtanCandidateGeneration(
	const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request,
	const GameplayDataRevision& activeNonValtanGameplayRevision,
	std::shared_ptr<const LostArk::Server::CGameplayCatalog>& candidate,
	GameplayDataRevision& candidateBootstrapContentRevision,
	GameplayDataRevision& candidateNonValtanGameplayRevision,
	std::string& status);

bool RuntimeGenerationEquals(
	const LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& left,
	const LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& right);

std::string BuildRuntimeActivePointerBytes(const LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& record);

bool ParseRuntimeActivePointer(
	const std::vector<uint8_t>& bytes,
	LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& record,
	std::string& status);

bool ReadOptionalRuntimeGameplayFile(
	const std::filesystem::path& root,
	const std::wstring_view name,
	bool& exists,
	std::vector<uint8_t>& bytes,
	std::string& status);
NS_END
