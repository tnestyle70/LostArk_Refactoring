#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 데이터 세대 준비와 반영 결과
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

NS_BEGIN(PacketFields)

// 준비 요청과 안내의 코덱이 공통으로 사용한다. 트랜잭션 순번과 두 revision·영역 마스크의 조합을 검사한다.
bool Is_Valid_DataRevisionPrepareIdentity(
	const uint32_t sequence,
	const GameplayDataRevision& baseRevision,
	const GameplayDataRevision& candidateRevision,
	const uint32_t requiredLaneMask)
{
	return 0u != sequence && baseRevision.Is_Valid() && candidateRevision.Is_Valid() &&
		   baseRevision != candidateRevision && Is_Valid_PresentationLaneMask(requiredLaneMask);
}

// Client의 준비 응답을 읽거나 쓸 때 성공·실패 영역과 상태의 조합이 일관되는지 검사한다.
bool Is_Valid_DataRevisionPrepareResponse(const C2S_DATA_REVISION_PREPARE_RESPONSE& message)
{
	const uint8_t rawStatus = static_cast<uint8_t>(message.eStatus);

	// 판단 1. 후보 세대에 관한 준비 응답에는 트랜잭션 순번과 실제 후보 리비전이 있어야 이전 승인과 구별할 수 있다.
	if (0u == message.iTransactionSequence || !message.CandidateRevision.Is_Valid() ||
		rawStatus >= static_cast<uint8_t>(DATA_REVISION_PREPARE_STATUS::END) ||
		!Is_Valid_PresentationLaneMask(message.iRequiredPresentationLaneMask) ||
		!Is_Valid_PresentationLaneMask(message.iPreparedPresentationLaneMask) ||
		!Is_Valid_PresentationLaneMask(message.iFailedPresentationLaneMask) ||
		0u != (message.iPreparedPresentationLaneMask & message.iFailedPresentationLaneMask))
	{
		return false;
	}

	switch (message.eStatus)
	{
	case DATA_REVISION_PREPARE_STATUS::READY:
		return 0u == message.iFailedPresentationLaneMask &&
			   (message.iPreparedPresentationLaneMask & message.iRequiredPresentationLaneMask) ==
				   message.iRequiredPresentationLaneMask &&
			   message.strReason.empty();
	case DATA_REVISION_PREPARE_STATUS::READY_DEGRADED:
		return 0u != message.iFailedPresentationLaneMask &&
			   0u == (message.iFailedPresentationLaneMask & message.iRequiredPresentationLaneMask) &&
			   (message.iPreparedPresentationLaneMask & message.iRequiredPresentationLaneMask) ==
				   message.iRequiredPresentationLaneMask &&
			   Is_Valid_BoundedReason(message.strReason, MAX_DATA_REVISION_REASON_BYTES, false);
	case DATA_REVISION_PREPARE_STATUS::NACK:
		return Is_Valid_BoundedReason(message.strReason, MAX_DATA_REVISION_REASON_BYTES, false);
	default:
		return false;
	}
}

// 세대 전환 결과를 읽거나 쓸 때 후보·활성 revision과 처리 결과의 조합을 검사한다.
bool Is_Valid_DataRevisionResult(const S2C_DATA_REVISION_RESULT& message)
{
	const uint8_t rawResult = static_cast<uint8_t>(message.eResult);

	// 판단 1. 적용 결과에 순번이나 후보 리비전이 빠지면 어느 세대 교체의 결과인지 결정하지 않고 거절한다.
	if (0u == message.iTransactionSequence || !message.CandidateRevision.Is_Valid() ||
		!message.ActiveRevision.Is_Valid() || rawResult >= static_cast<uint8_t>(DATA_REVISION_RESULT::END))
	{
		return false;
	}

	if (DATA_REVISION_RESULT::COMMITTED == message.eResult)
	{
		return message.ActiveRevision == message.CandidateRevision && message.strReason.empty();
	}

	return message.ActiveRevision != message.CandidateRevision &&
		   Is_Valid_BoundedReason(message.strReason, MAX_DATA_REVISION_REASON_BYTES, false);
}

NS_END

// 호출 · CNetworkManager::Send_DataRevisionPrepareRequest(NetworkManager_Revision.cpp), Client::CValtanTuningCommandService::Send_PrepareRequest(ValtanTuningCommandService.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DATA_REVISION_PREPARE_REQUEST& message)
{
	// 판단 1. 데이터 교체 준비 요청은 트랜잭션 순번과 기준·후보 리비전이 같은 변경을 가리켜야 한다.
	if (!Is_Valid_DataRevisionPrepareIdentity(
			message.iTransactionSequence,
			message.BaseRevision,
			message.CandidateRevision,
			message.iRequiredPresentationLaneMask))
	{
		return false;
	}

	writer.Write_U32(message.iTransactionSequence);

	if (!Write_GameplayDataRevision(writer, message.BaseRevision) ||
		!Write_GameplayDataRevision(writer, message.CandidateRevision))
	{
		return false;
	}

	writer.Write_U32(message.iRequiredPresentationLaneMask);

	return true;
}

// 호출 · CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
bool Read_Message(CPacketReader& reader, C2S_DATA_REVISION_PREPARE_REQUEST& message)
{
	C2S_DATA_REVISION_PREPARE_REQUEST decoded{};

	// 판단 1. 기준·후보 리비전을 모두 읽은 뒤 준비 요청 전체의 식별 규칙을 확인한다.
	if (!reader.Read_U32(decoded.iTransactionSequence) || !Read_GameplayDataRevision(reader, decoded.BaseRevision) ||
		!Read_GameplayDataRevision(reader, decoded.CandidateRevision) ||
		!reader.Read_U32(decoded.iRequiredPresentationLaneMask) ||
		!Is_Valid_DataRevisionPrepareIdentity(
			decoded.iTransactionSequence,
			decoded.BaseRevision,
			decoded.CandidateRevision,
			decoded.iRequiredPresentationLaneMask))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameData_Manager::Send_DataRevisionPrepare(GameData_Manager.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DATA_REVISION_PREPARE& message)
{
	// 판단 1. 서버의 준비 통지는 어떤 트랜잭션의 어느 후보인지를 클라이언트가 대조할 수 있어야 한다.
	if (!Is_Valid_DataRevisionPrepareIdentity(
			message.iTransactionSequence,
			message.BaseRevision,
			message.CandidateRevision,
			message.iRequiredPresentationLaneMask))
	{
		return false;
	}

	writer.Write_U32(message.iTransactionSequence);

	if (!Write_GameplayDataRevision(writer, message.BaseRevision) ||
		!Write_GameplayDataRevision(writer, message.CandidateRevision))
	{
		return false;
	}

	writer.Write_U32(message.iRequiredPresentationLaneMask);

	return true;
}

// 호출 · CNetworkManager::Handle_DataRevisionPrepare(NetworkManager_Revision.cpp)
bool Read_Message(CPacketReader& reader, S2C_DATA_REVISION_PREPARE& message)
{
	S2C_DATA_REVISION_PREPARE decoded{};

	// 판단 1. 교체 순번과 리비전 쌍을 완전히 복원한 경우에만 준비 통지로 넘긴다.
	if (!reader.Read_U32(decoded.iTransactionSequence) || !Read_GameplayDataRevision(reader, decoded.BaseRevision) ||
		!Read_GameplayDataRevision(reader, decoded.CandidateRevision) ||
		!reader.Read_U32(decoded.iRequiredPresentationLaneMask) ||
		!Is_Valid_DataRevisionPrepareIdentity(
			decoded.iTransactionSequence,
			decoded.BaseRevision,
			decoded.CandidateRevision,
			decoded.iRequiredPresentationLaneMask))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DataRevisionPrepareResponse(NetworkManager_Revision.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DATA_REVISION_PREPARE_RESPONSE& message)
{
	// 판단 1. 준비 응답은 같은 트랜잭션에 대해 준비 결과와 세대 식별 정보가 맞는지 확인한다.
	if (!Is_Valid_DataRevisionPrepareResponse(message))
	{
		return false;
	}

	writer.Write_U32(message.iTransactionSequence);

	if (!Write_GameplayDataRevision(writer, message.CandidateRevision))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eStatus));
	writer.Write_U32(message.iRequiredPresentationLaneMask);
	writer.Write_U32(message.iPreparedPresentationLaneMask);
	writer.Write_U32(message.iFailedPresentationLaneMask);

	return writer.Write_String(message.strReason, MAX_DATA_REVISION_REASON_BYTES);
}

// 호출 · CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
bool Read_Message(CPacketReader& reader, C2S_DATA_REVISION_PREPARE_RESPONSE& message)
{
	C2S_DATA_REVISION_PREPARE_RESPONSE decoded{};
	uint8_t rawStatus = 0;

	if (!reader.Read_U32(decoded.iTransactionSequence) ||
		!Read_GameplayDataRevision(reader, decoded.CandidateRevision) || !reader.Read_U8(rawStatus) ||
		rawStatus >= static_cast<uint8_t>(DATA_REVISION_PREPARE_STATUS::END) ||
		!reader.Read_U32(decoded.iRequiredPresentationLaneMask) ||
		!reader.Read_U32(decoded.iPreparedPresentationLaneMask) ||
		!reader.Read_U32(decoded.iFailedPresentationLaneMask) ||
		!reader.Read_String(decoded.strReason, MAX_DATA_REVISION_REASON_BYTES))
	{
		return false;
	}

	decoded.eStatus = static_cast<DATA_REVISION_PREPARE_STATUS>(rawStatus);

	// 판단 1. 준비 상태를 해석한 뒤 받은 리비전과의 조합을 검증해 승인 절차에 넘긴다.
	if (!Is_Valid_DataRevisionPrepareResponse(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameData_Manager::Send_DataRevisionResult(GameData_Manager.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DATA_REVISION_RESULT& message)
{
	// 판단 1. 세대 적용 결과는 해당 트랜잭션과 결과 값의 유효성을 확인한 뒤 기록한다.
	if (!Is_Valid_DataRevisionResult(message))
	{
		return false;
	}

	writer.Write_U32(message.iTransactionSequence);

	if (!Write_GameplayDataRevision(writer, message.CandidateRevision) ||
		!Write_GameplayDataRevision(writer, message.ActiveRevision))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	return writer.Write_String(message.strReason, MAX_DATA_REVISION_REASON_BYTES);
}

// 호출 · CNetworkManager::Handle_DataRevisionResult(NetworkManager_Revision.cpp)
bool Read_Message(CPacketReader& reader, S2C_DATA_REVISION_RESULT& message)
{
	S2C_DATA_REVISION_RESULT decoded{};
	uint8_t rawResult = 0;

	if (!reader.Read_U32(decoded.iTransactionSequence) ||
		!Read_GameplayDataRevision(reader, decoded.CandidateRevision) ||
		!Read_GameplayDataRevision(reader, decoded.ActiveRevision) || !reader.Read_U8(rawResult) ||
		rawResult >= static_cast<uint8_t>(DATA_REVISION_RESULT::END) ||
		!reader.Read_String(decoded.strReason, MAX_DATA_REVISION_REASON_BYTES))
	{
		return false;
	}

	decoded.eResult = static_cast<DATA_REVISION_RESULT>(rawResult);

	// 판단 1. 결과 세대와 적용 상태의 조합이 유효해야 현재 교체 요청의 최종 통지로 받아들인다.
	if (!Is_Valid_DataRevisionResult(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

NS_END
