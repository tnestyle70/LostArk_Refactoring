#pragma once

#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client::KoukuRaidDetail)
// 대표 호출 위치 · CKoukuRaidPlaybackSession::Update (runEpoch에 reply.iRunEpoch 전달)
inline void Record_KoukuRaidRequestEvent(
	const string_view eventName,
	const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request,
	const uint64_t worldGeneration,
	const uint32_t runEpoch,
	const string_view reason) noexcept
{
	try
	{
		CNetworkManager::Get().Record_SessionEvent(
			eventName,
			"request=" + std::to_string(request.iRequestSequence) +
				"; operation=" + std::to_string(unsigned(request.eOperation)) +
				"; worldGeneration=" + std::to_string(worldGeneration) + "; runEpoch=" + std::to_string(runEpoch) +
				"; gate=" + request.strStartGateId + "; reason=" + string(reason));
	}
	catch (...)
	{
	} // 진단 기록은 입장 판정이나 요청 소유권을 변경하지 않는다.
}

// 대표 호출 위치 · CKoukuRaidPlaybackSession::Update_Readiness (expected에 state.iActionSourceRevision 전달)
// 요청한 revision과 현재 revision을 함께 기록해 게시 상태가 달라진 이유를 설명한다.
inline string RevisionMismatch(const char* source, const uint32_t expected, const uint32_t actual)
{
	return string(source) + " revision mismatch: expected " + std::to_string(expected) + ", current " +
		   std::to_string(actual) + ". Wait for Publish to finish, then retry Complete Play.";
}
NS_END
