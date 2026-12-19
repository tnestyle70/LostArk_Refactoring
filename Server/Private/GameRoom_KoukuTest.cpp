// 룸의 쿠크 패턴·묶음 실행 승인과 진행·잔여 객체 정리를 처리한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Gameplay/CombatCollisionContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

size_t CGameRoom::Remove_ExpiredDrafts(unordered_map<SESSION_ID, KOUKU_DRAFT_UPLOAD>& entries, const uint64_t now)
{
	const auto initialSize = entries.size();

	for (auto it = entries.begin(); it != entries.end();)
	{
		const auto& entry = *it;

		if (now - entry.second.iStartedAtMs > 30000u)
		{
			it = entries.erase(it);
		}
		else
		{
			++it;
		}
	}

	return initialSize - entries.size();
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_KoukuDraftContracts(ServerGameplayContractTests_KoukuProduct.cpp)
void CGameRoom::Handle_KoukuSaydonDraftChunk(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK& chunk)
{
	// 판단 1. Release 편집 재생도 동일한 길이·revision·session·수명 검사를 거친 draft만 업로드한다.
	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || !m_PlayerIdBySessionId.contains(sessionId) ||
		m_KoukuRaid.Is_Running())
	{
		return;
	}

	CPacketWriter shape;

	if (!Write_Message(shape, chunk))
	{
		m_KoukuDraftUploads.erase(sessionId);
		return;
	}

	const auto now = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
			.count());

	Remove_ExpiredDrafts(m_KoukuDraftUploads, now);

	const auto receipt = m_KoukuSaydonPatternTestReceiptBySessionId.find(sessionId);

	if (receipt != m_KoukuSaydonPatternTestReceiptBySessionId.end() &&
		chunk.iRequestSequence <= receipt->second.Request.iRequestSequence)
	{
		return;
	}

	// 판단 2. 오프셋 0은 전송을 새로 시작하는 조각이다. 세션에 더 최신 요청이 보관되어 있다면 뒤늦은 첫 조각으로 현재 업로드를 비우지 않는다.
	if (!chunk.iOffsetBytes)
	{
		auto& upload = m_KoukuDraftUploads[sessionId];

		if (upload.iRequestSequence > chunk.iRequestSequence)
		{
			return;
		}

		upload = {};
		upload.iRequestSequence = chunk.iRequestSequence;
		upload.iTotalBytes = chunk.iTotalBytes;
		upload.RowsRevision = chunk.RowsRevision;
		upload.iStartedAtMs = now;
	}

	const auto found = m_KoukuDraftUploads.find(sessionId);

	if (found == m_KoukuDraftUploads.end())
	{
		return;
	}

	auto& upload = found->second;

	if (upload.iRequestSequence > chunk.iRequestSequence)
	{
		return;
	}

	if (upload.iRequestSequence != chunk.iRequestSequence || upload.iTotalBytes != chunk.iTotalBytes ||
		upload.RowsRevision != chunk.RowsRevision || upload.Rows.size() != chunk.iOffsetBytes)
	{
		m_KoukuDraftUploads.erase(found);
		return;
	}

	upload.Rows.append(chunk.strBytes);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_KoukuProduct(ServerGameplayContractTests_KoukuProduct.cpp)
void CGameRoom::Handle_KoukuSaydonPatternTest(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};

	// 판단 1. 정규 쿠크 레이드가 실행 중이면 단독 패턴 테스트로 그 패턴 소유권을 빼앗지 않는다. 현재 요청 번호에 맞는 거절을 돌려준다.
	if (m_KoukuRaid.Is_Running())
	{
		result.iRequestSequence = request.iRequestSequence;
		result.eOperation = request.eOperation;
		result.Scope = request.Scope;
		result.strRequestedPatternId = request.strPatternId;
		result.strBundleId = request.strBundleId;
		result.iExpectedRunEpoch = request.iExpectedRunEpoch;
		result.eResult = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_BUSY;
		result.PinnedGameplayRevision = m_KoukuRaid.Get_Run().State.PinnedGameplayRevision;
		result.iPinnedSourceRevision = m_KoukuRaid.Get_Run().State.iActionSourceRevision;
		result.strReason = "Complete Play owns this room; stop its raid epoch before testing";
	}
	else
	{
		(void)Evaluate_KoukuSaydonPatternTest(sessionId, request, result);
	}

	if (!Send_KoukuSaydonPatternTestResult(session, result))
	{
		session->Request_Close();
	}
}

LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT CGameRoom::Reject_KoukuTest(
	LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& outResult,
	const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT result,
	string reason)
{
	outResult.eResult = result;
	outResult.iRoomTestEpoch = 0u;
	outResult.iBossNetEntityId = INVALID_NET_ENTITY_ID;
	outResult.strResolvedPatternId.clear();
	outResult.iPatternSequence = 0u;
	outResult.iStageIndex = 0u;
	outResult.strReason = std::move(reason);

	return result;
}

bool CGameRoom::Is_SameTestRequest(
	const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& left,
	const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& right)
{
	return left.iRequestSequence == right.iRequestSequence && left.eOperation == right.eOperation &&
		   left.Scope.eWorldId == right.Scope.eWorldId && left.Scope.strEncounterId == right.Scope.strEncounterId &&
		   left.Scope.strBossPlacementId == right.Scope.strBossPlacementId &&
		   left.Scope.strBossArchetypeId == right.Scope.strBossArchetypeId &&
		   left.Scope.ExpectedGameplayRevision == right.Scope.ExpectedGameplayRevision &&
		   left.Scope.iExpectedSourceRevision == right.Scope.iExpectedSourceRevision &&
		   left.Scope.DraftRowsRevision == right.Scope.DraftRowsRevision && left.strPatternId == right.strPatternId &&
		   left.strBundleId == right.strBundleId && left.iExpectedRunEpoch == right.iExpectedRunEpoch &&
		   left.Scope.strGateId == right.Scope.strGateId && left.iMarioTestStartStage == right.iMarioTestStartStage &&
		   left.iMarioTestSeed == right.iMarioTestSeed;
}

const BOSS_PATTERN_DEFINITION* CGameRoom::Find_TestPattern(
	const vector<BOSS_PATTERN_DEFINITION>* definitions, const string& id)
{
	auto found = definitions->begin();

	for (; found != definitions->end(); ++found)
	{
		const auto& item = *found;

		if (item.strPatternId == id)
		{
			break;
		}
	}

	return found == definitions->end() ? nullptr : &*found;
}

bool CGameRoom::Is_GateOwner(const string& gate, const string& placement)
{
	return (gate == "GATE1" &&
			(placement == "boss.koukusaydon.g1.kouku" || placement == "boss.koukusaydon.g1.saydon")) ||
		   (gate == "GATE2" &&
			(placement == "boss.koukusaydon.g2.kouku" || placement == "boss.koukusaydon.g2.big-saydon")) ||
		   (gate == "GATE3" && placement == "boss.koukusaydon.g3.saydon") ||
		   (gate == "BINGO" && placement == "boss.koukusaydon.bingo.saydon");
}

bool CGameRoom::Is_InMarioStage(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& pair)
{
	return pair.second.iMarioStage != 0u;
}

// 주요 호출 · CGameRoom::Handle_KoukuSaydonPatternTest, CGameRoom::Start_KoukuBingoSpecialPattern(GameRoom_KoukuRaidFlow.cpp)
LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT CGameRoom::Evaluate_KoukuSaydonPatternTest(
	const SESSION_ID sessionId,
	const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& request,
	LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& outResult,
	const bool continueRaid,
	const vector<SERVER_WORLD_ENTITY>* stagedBosses)
{
	outResult = {};
	outResult.iRequestSequence = request.iRequestSequence;
	outResult.eOperation = request.eOperation;
	outResult.Scope = request.Scope;
	outResult.strRequestedPatternId = request.strPatternId;
	outResult.strBundleId = request.strBundleId;
	outResult.iExpectedRunEpoch = request.iExpectedRunEpoch;
	outResult.PinnedGameplayRevision = m_GameplayCatalog.Get_ActiveRevision();
	outResult.iPinnedSourceRevision = CKoukuSaydonBrain::Resolve_ProductSourceRevision(m_GameplayCatalog.Active());

	if (m_pKoukuPublishedProductGeneration &&
		m_pKoukuPublishedProductGeneration->Has_SameNonKoukuGameplay(m_GameplayCatalog.Active()))
	{
		outResult.iPinnedSourceRevision =
			CKoukuSaydonBrain::Resolve_ProductSourceRevision(*m_pKoukuPublishedProductGeneration);
	}

#ifndef _DEBUG
	if (request.iMarioTestStartStage || request.iMarioTestSeed)
	{
		return Reject_KoukuTest(
			outResult,
			KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_RELEASE_BUILD,
			"Release playback does not accept Mario test overrides");
	}
#endif

	const auto previous = m_KoukuSaydonPatternTestReceiptBySessionId.find(sessionId);

	// 판단 1. 이전 번호 이하의 시험 요청은 먼저 동일 요청인지 확인한다. 새 자료를 검증하거나 보스를 다시 준비하기 전에 중복과 오래된 요청을 분리한다.
	if (m_KoukuSaydonPatternTestReceiptBySessionId.end() != previous &&
		request.iRequestSequence <= previous->second.Request.iRequestSequence)
	{
		// 판단 1-1. 내용까지 같으면 보관한 결과에서 응답을 재구성한다. 요청을 다시 실행하지 않고도 이미 대기열에 들어간 동일 시험의 상태를 돌려준다.
		if (Is_SameTestRequest(request, previous->second.Request))
		{
			outResult = previous->second.Result;

			// 판단 1-1-1. 이전 요청이 대기열 등록까지 성공한 경우에만 재전송을 중복 수락으로 바꾼다. 마지막 생애주기 정보가 있으면 그 시점도 함께 복원한다.
			if (KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED == previous->second.Result.eResult)
			{
				outResult.eResult = KOUKUSAYDON_PATTERN_TEST_RESULT::DUPLICATE_IGNORED;

				if (previous->second.LastLifecycle)
				{
					const auto& lifecycle = *previous->second.LastLifecycle;
					outResult.strResolvedPatternId = lifecycle.strPatternId;
					outResult.iPatternSequence = lifecycle.iPatternSequence;
					outResult.iStageIndex = lifecycle.iStageIndex;
				}
			}

			return outResult.eResult;
		}

		return Reject_KoukuTest(
			outResult,
			KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_STALE_REQUEST,
			"KoukuSaydon test request sequence is stale or reused");
	}

	using OP = KOUKUSAYDON_PATTERN_TEST_OPERATION;
	using RESULT = KOUKUSAYDON_PATTERN_TEST_RESULT;
	using PHASE = KOUKUSAYDON_PATTERN_TEST_PHASE;
	const bool bundleRequest = request.eOperation == OP::PLAY_BUNDLE || request.eOperation == OP::RESTART_BUNDLE;
	const bool restart = request.eOperation == OP::RESTART_BUNDLE;
	const bool running = m_KoukuSaydonPatternTest.ePhase != PHASE::INACTIVE;
	const bool ownsRun = m_KoukuSaydonPatternTest.iRoomTestEpoch != 0u;
	CPacketWriter shape;

	if (!Write_Message(shape, request) || m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA ||
		request.Scope.eWorldId != m_eWorldId || request.Scope.strEncounterId != KOUKUSAYDON_G1_ENCOUNTER_ID)
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_SCOPE_MISMATCH,
			"KoukuSaydon test world/session/selection scope is invalid");
	}

	if (continueRaid && (!ownsRun || running || restart ||
						 (request.eOperation != OP::PLAY_SELECTED && request.eOperation != OP::PLAY_BUNDLE) ||
						 !m_KoukuRaid.Is_Running() || m_KoukuRaid.Get_Run().iOwnerSessionId != sessionId ||
						 m_KoukuRaid.Get_Run().iTestEpoch != m_KoukuSaydonPatternTest.iRoomTestEpoch ||
						 m_KoukuSaydonPatternTest.iOwnerSessionId != sessionId ||
						 m_KoukuRaid.Get_Run().State.strGateId != request.Scope.strGateId ||
						 m_KoukuSaydonPatternTest.Request.Scope.strGateId != request.Scope.strGateId ||
						 m_KoukuSaydonPatternTest.PinnedGameplayRevision != request.Scope.ExpectedGameplayRevision ||
						 m_KoukuSaydonPatternTest.iPinnedSourceRevision != request.Scope.iExpectedSourceRevision))
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_STALE_REQUEST,
			"Automatic continuation lost its completed raid occurrence");
	}

	const bool controlsRun = request.eOperation == OP::STOP || restart;
	const bool draftRequest = request.Scope.DraftRowsRevision.Is_Valid();

	if (draftRequest &&
		(continueRaid || stagedBosses ||
		 (!controlsRun && request.eOperation != OP::PLAY_SELECTED && request.eOperation != OP::PLAY_BUNDLE)))
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_SCOPE_MISMATCH,
			"Memory draft playback requires a selected pattern or bundle");
	}

	if (stagedBosses &&
		(continueRaid || (request.eOperation != OP::PLAY_SELECTED && request.eOperation != OP::PLAY_BUNDLE) ||
		 !m_KoukuRaid.Is_Running() || m_KoukuRaid.Get_Run().iOwnerSessionId != sessionId))
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_SCOPE_MISMATCH,
			"Staged admission requires the active raid owner");
	}

	const auto expectedGameplay = (controlsRun && ownsRun) || continueRaid
									  ? m_KoukuSaydonPatternTest.PinnedGameplayRevision
									  : m_GameplayCatalog.Get_ActiveRevision();

	if (request.Scope.ExpectedGameplayRevision != expectedGameplay)
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_REVISION_MISMATCH,
			"KoukuSaydon test expected gameplay revision is not active");
	}

	// 판단 2. 실행 중인 시험을 제어할 때는 소유 세션과 기대 실행 번호를 모두 대조한다. 같은 패턴 ID라도 과거 시험이 새 실행을 멈추지 못한다.
	if (controlsRun)
	{
		if (!ownsRun || m_KoukuSaydonPatternTest.iOwnerSessionId != sessionId ||
			request.iExpectedRunEpoch != m_KoukuSaydonPatternTest.iRoomTestEpoch ||
			request.strBundleId != m_KoukuSaydonPatternTest.Request.strBundleId ||
			request.Scope.strGateId != m_KoukuSaydonPatternTest.Request.Scope.strGateId ||
			request.Scope.DraftRowsRevision != m_KoukuSaydonPatternTest.Request.Scope.DraftRowsRevision)
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_STALE_REQUEST,
				"Stop/restart does not own the exact active run epoch");
		}

		outResult.PinnedGameplayRevision = m_KoukuSaydonPatternTest.PinnedGameplayRevision;
		outResult.iPinnedSourceRevision = m_KoukuSaydonPatternTest.iPinnedSourceRevision;

		if (request.Scope.iExpectedSourceRevision != outResult.iPinnedSourceRevision)
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_SOURCE_REVISION_MISMATCH,
				"Stop/restart must name the original run Product revision; stop that run before playing a newly published Product");
		}

		// 판단 2-1. 중단 응답은 실제 실행 멤버의 마지막 상태에서 구성한다. 흐름을 비우기 전에 취소 대상의 식별자를 확보한다.
		if (request.eOperation == OP::STOP)
		{
			const auto& member = m_KoukuSaydonPatternTest.Members.front();
			outResult.eResult = RESULT::STOPPED;
			outResult.iRoomTestEpoch = m_KoukuSaydonPatternTest.iRoomTestEpoch;
			outResult.iCommonStartTick = m_KoukuSaydonPatternTest.iCommonStartTick;
			outResult.iBossNetEntityId = member.iBossEntityId;
			outResult.strResolvedPatternId = member.PatternIds[member.iPatternIndex];
			outResult.iPatternSequence = member.iPatternSequence;
			Clear_KoukuSaydonPatternTest();
			m_KoukuSaydonPatternTestReceiptBySessionId[sessionId] = {request, outResult, nullopt};
			return outResult.eResult;
		}
	}
	else if (running && !stagedBosses)
	{
		return Reject_KoukuTest(outResult, RESULT::REJECTED_BUSY, "KoukuSaydon room already owns a test run");
	}

	shared_ptr<const CGameplayCatalog> productGeneration = (restart || continueRaid)
															   ? m_KoukuSaydonPatternTest.pProductGeneration
															   : m_GameplayCatalog.Get_ActiveGeneration();

	if (!draftRequest && !restart && !continueRaid && m_pKoukuPublishedProductGeneration &&
		m_pKoukuPublishedProductGeneration->Has_SameNonKoukuGameplay(m_GameplayCatalog.Active()))
	{
		productGeneration = m_pKoukuPublishedProductGeneration;
	}

	if (!productGeneration)
	{
		productGeneration = m_GameplayCatalog.Get_ActiveGeneration();
	}

	// 판단 3. 실행 전 초안 요청은 저장 중인 밸런스 후보와 겹치지 않아야 한다. 별도 초안을 적용하며 확정 중인 제품 수치를 덮는 경우를 막는다.
	if (draftRequest && !controlsRun)
	{
		if (!m_StagedNumericEntries.empty())
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_BUSY,
				"Balance numbers are being saved; retry the draft after the numeric result");
		}

		const auto found = m_KoukuDraftUploads.find(sessionId);
		const auto now = static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
				.count());

		if (found == m_KoukuDraftUploads.end() || found->second.iRequestSequence != request.iRequestSequence ||
			found->second.RowsRevision != request.Scope.DraftRowsRevision ||
			found->second.Rows.size() != found->second.iTotalBytes || now - found->second.iStartedAtMs > 30000u)
		{
			m_KoukuDraftUploads.erase(sessionId);
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_SOURCE_REVISION_MISMATCH,
				"Memory draft upload is incomplete, expired or belongs to another request");
		}

		string rows = std::move(found->second.Rows);

		m_KoukuDraftUploads.erase(found);

		auto candidate = std::make_shared<CGameplayCatalog>();

		if (!candidate->Load_DraftKoukuProduct(m_GameplayCatalog.Active(), rows, request.Scope.DraftRowsRevision))
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_UNSUPPORTED_PATTERN,
				("Memory draft rejected: " + candidate->Get_Status())
					.substr(0u, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES));
		}

		productGeneration = std::move(candidate);
	}

	// 판단 4. 게시판 시험에서 클라이언트의 원본 revision이 달라졌으면 현재 세대로 재확인한다. 재시작이나 초안 재생에 같은 재조회 규칙을 적용하지 않는다.
	if (!draftRequest && !restart &&
		request.Scope.iExpectedSourceRevision != CKoukuSaydonBrain::Resolve_ProductSourceRevision(*productGeneration))
	{
		if (!m_StagedNumericEntries.empty())
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_BUSY,
				"Balance numbers are being saved; retry Product reload after the numeric result");
		}

		auto candidate = std::make_shared<CGameplayCatalog>();

		if (!candidate->Load_PublishedKoukuProduct(m_GameplayCatalog.Active()))
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_SOURCE_REVISION_MISMATCH,
				"KoukuSaydon published Product was not admitted: " + candidate->Get_Status());
		}

		const auto publishedSource = CKoukuSaydonBrain::Resolve_ProductSourceRevision(*candidate);

		if (publishedSource != request.Scope.iExpectedSourceRevision ||
			publishedSource < outResult.iPinnedSourceRevision)
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_SOURCE_REVISION_MISMATCH,
				"KoukuSaydon Product revision mismatch: requested " +
					std::to_string(request.Scope.iExpectedSourceRevision) + ", published " +
					std::to_string(publishedSource) + ". Publish the saved PRODUCT and reload the inventory.");
		}

		if (!candidate->Has_SameNonKoukuGameplay(m_GameplayCatalog.Active()))
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_REVISION_MISMATCH,
				"KoukuSaydon reload cannot change player/boss balance or other encounters; restart Server to apply those separately published changes");
		}

		productGeneration = std::move(candidate);
	}

	if (nullptr == productGeneration ||
		request.Scope.iExpectedSourceRevision != CKoukuSaydonBrain::Resolve_ProductSourceRevision(*productGeneration))
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_SOURCE_REVISION_MISMATCH,
			"KoukuSaydon exact run Product revision is unavailable");
	}

	const auto& catalog = *productGeneration;
	const auto* definitions = catalog.Find_BossPatterns(request.Scope.strEncounterId);

	if (!definitions)
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_UNKNOWN_PATTERN,
			"KoukuSaydon Product patterns are unavailable");
	}

	KOUKUSAYDON_PATTERN_TEST_STATE staged;
	staged.ePhase = PHASE::PENDING;
	staged.iOwnerSessionId = sessionId;
	staged.Request = request;
	staged.iRoomTestEpoch = continueRaid ? m_KoukuSaydonPatternTest.iRoomTestEpoch : m_iNextKoukuSaydonPatternTestEpoch;
	staged.PinnedGameplayRevision = request.Scope.ExpectedGameplayRevision;
	staged.iPinnedSourceRevision = request.Scope.iExpectedSourceRevision;
	staged.pProductGeneration = std::move(productGeneration);
	staged.iCommonStartTick = m_iServerTick == 0u ? 1u : Add_ServerTicksSkippingReservedZero(m_iServerTick, 1u);
	vector<BOSS_PATTERN_BUNDLE_MEMBER> requestedMembers;

	// 판단 5. 묶음 시험은 요청한 묶음의 소유 인카운터와 범위가 맞아야 한다. 이름이 있는 다른 관문의 묶음을 시험 구성에 끼우지 않는다.
	if (bundleRequest)
	{
		const auto* bundle = catalog.Find_BossPatternBundle(request.strBundleId);

		if (!bundle || bundle->strEncounterId != request.Scope.strEncounterId ||
			bundle->strGateId != request.Scope.strGateId || bundle->Members.empty())
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_UNKNOWN_PATTERN,
				"KoukuSaydon bundle is not admitted in the requested Gate");
		}

		requestedMembers = bundle->Members;
	}
	else
	{
		requestedMembers.push_back({"single", request.strPatternId, request.Scope.strBossPlacementId, 0u});
	}

	set<NET_ENTITY_ID> reservedBosses;
	set<string> ownedWorldInstances;
	size_t playerModeOwners = 0u;

	for (const auto& sourceMember : requestedMembers)
	{
		const auto* placement = Find_Placement(sourceMember.strTargetBossPlacementId);

		if (!placement || placement->eKind != WORLD_BOOTSTRAP_KIND::BOSS ||
			placement->strEncounterId != request.Scope.strEncounterId ||
			(bundleRequest && !Is_GateOwner(request.Scope.strGateId, placement->strPlacementId)) ||
			(!bundleRequest && placement->strArchetypeId != request.Scope.strBossArchetypeId))
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_SCOPE_MISMATCH,
				"KoukuSaydon target placement/Gate/archetype does not match Product");
		}

		const SERVER_WORLD_ENTITY* boss = nullptr;

		// 판단 6. 새로 준비한 보스 목록을 넘긴 경로에서는 그 목록에서 시험 범위의 보스를 찾는다. 아직 확정하지 않은 객체를 기존 룸 목록에서 찾지 않는다.
		if (stagedBosses)
		{
			auto found = stagedBosses->begin();

			for (; found != stagedBosses->end(); ++found)
			{
				const auto& candidate = *found;

				if (candidate.strPlacementId == placement->strPlacementId &&
					candidate.strArchetypeId == placement->strArchetypeId)
				{
					break;
				}
			}

			if (found != stagedBosses->end())
			{
				boss = &*found;
			}
		}
		else
		{
			boss = Find_KoukuSaydonArenaBoss(placement->strPlacementId, placement->strArchetypeId);
		}

		if (!boss)
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_NO_BOSS,
				"KoukuSaydon target is not spawned: " + placement->strPlacementId);
		}

		if (!boss->iCurrentHp || boss->eAction == SERVER_ENTITY_ACTION::DEAD)
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_BOSS_DEAD,
				"KoukuSaydon target is dead: " + placement->strPlacementId);
		}

		if (!reservedBosses.insert(boss->iNetEntityId).second ||
			(!boss->strPatternId.empty() && !(restart && Find_KoukuTestMember(boss->iNetEntityId))))
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_BUSY,
				"KoukuSaydon target is duplicated or already owns an occurrence");
		}

		KOUKUSAYDON_PATTERN_TEST_MEMBER member;
		member.strMemberId = sourceMember.strMemberId;
		member.iBossEntityId = boss->iNetEntityId;
		member.iScheduledStartTick = Add_ServerTicksSkippingReservedZero(
			staged.iCommonStartTick,
			CKoukuSaydonLogicRuntime::Ticks_FromMs(sourceMember.iStartOffsetMs));
		member.iNextStartTick = member.iScheduledStartTick;
		string status;

		// 판단 7. 전체 재생은 단일 패턴이 아니라 인카운터의 게시된 연속 목록을 준비한다. 목록이 없으면 첫 패턴만 실행해 전체 재생으로 보고하지 않는다.
		if (request.eOperation == OP::PLAY_ALL)
		{
			const auto* sequence = catalog.Find_BossPatternSequence(request.Scope.strEncounterId);

			if (!sequence || !CKoukuSaydonBrain::Select_AnimationOnlySequence(
								 *definitions,
								 *sequence,
								 boss->strArchetypeId,
								 member.PatternIds,
								 member.TransitionTicks,
								 status,
								 request.Scope.strGateId,
								 placement->strPlacementId))
			{
				return Reject_KoukuTest(
					outResult,
					RESULT::REJECTED_NO_PRODUCT_SEQUENCE,
					status.empty() ? "KoukuSaydon sequential Product is unavailable" : status);
			}
		}
		else
		{
			member.PatternIds.push_back(sourceMember.strPatternId);
		}

		vector<string> toCheck = member.PatternIds;
		set<string> visited, memberWorlds;

		for (size_t index = 0; index < toCheck.size(); ++index)
		{
			if (!visited.insert(toCheck[index]).second)
			{
				continue;
			}

			const auto* pattern = Find_TestPattern(definitions, toCheck[index]);

			if (!pattern)
			{
				return Reject_KoukuTest(
					outResult,
					RESULT::REJECTED_UNKNOWN_PATTERN,
					"KoukuSaydon member/follow-up pattern is missing: " + toCheck[index]);
			}

			if (!CKoukuSaydonBrain::Validate_AnimationOnlyPattern(*pattern, status))
			{
				return Reject_KoukuTest(outResult, RESULT::REJECTED_UNSUPPORTED_PATTERN, status);
			}

			const bool admitsBody = pattern->TestBossArchetypeIds.empty()
										? boss->strArchetypeId == KOUKUSAYDON_G1_BOSS_ARCHETYPE_ID
										: std::find(
											  pattern->TestBossArchetypeIds.begin(),
											  pattern->TestBossArchetypeIds.end(),
											  boss->strArchetypeId) != pattern->TestBossArchetypeIds.end();

			// 앙코르도 MN_RPCT_05의 몸체와 지팡이를 사용하므로 저장된 로컬
			// 공격을 재사용한다. 관문 배치, 플레이어 모드, 카메라는 각 소유자가 계속 관리한다.
			const bool encoreReplay =
				!bundleRequest && placement->strPlacementId == "boss.koukusaydon.bingo.saydon" &&
				boss->strArchetypeId == "BOSS_KOUKUSAYDON_BINGO_SAYDON" && pattern->strGateId == "GATE3" &&
				pattern->strTargetBossPlacementId == "boss.koukusaydon.g3.saydon" &&
				std::find(
					pattern->TestBossArchetypeIds.begin(),
					pattern->TestBossArchetypeIds.end(),
					"BOSS_KOUKUSAYDON_G3_SAYDON") != pattern->TestBossArchetypeIds.end() &&
				pattern->WorldSequences.empty() && pattern->SceneProfiles.empty() &&
				pattern->MechanicTriggers.empty() && pattern->LogicWindows.empty() && !pattern->BossMotion &&
				(request.Scope.strGateId.empty() || request.Scope.strGateId == "BINGO");

			if (!encoreReplay && (!admitsBody ||
								  (bundleRequest && (pattern->strGateId != request.Scope.strGateId ||
													 pattern->strTargetBossPlacementId != placement->strPlacementId)) ||
								  (!pattern->strTargetBossPlacementId.empty() &&
								   pattern->strTargetBossPlacementId != placement->strPlacementId) ||
								  (!request.Scope.strGateId.empty() && !pattern->strGateId.empty() &&
								   request.Scope.strGateId != pattern->strGateId)))
			{
				return Reject_KoukuTest(
					outResult,
					RESULT::REJECTED_UNSUPPORTED_PATTERN,
					"KoukuSaydon member/follow-up body or Gate target differs from Product");
			}

			if (!Is_KoukuBossMotionNavigable(*pattern, m_ServerNavigation))
			{
				return Reject_KoukuTest(
					outResult,
					RESULT::REJECTED_UNSUPPORTED_PATTERN,
					"KoukuSaydon Boss Motion leaves active navigation");
			}

			if (pattern->bResetBossToSpawn &&
				(!m_ServerNavigation.Is_PointWalkableExact(boss->fSpawnPositionX, boss->fSpawnPositionZ) ||
				 !std::isfinite(boss->fSpawnPositionY)))
			{
				return Reject_KoukuTest(
					outResult,
					RESULT::REJECTED_UNSUPPORTED_PATTERN,
					"KoukuSaydon spawn reset is not on active navigation");
			}

			for (const auto& trigger : pattern->MechanicTriggers)
			{
				member.bOwnsPlayerMode = member.bOwnsPlayerMode ||
										 trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::HUD_ENTER ||
										 trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_HIDE_NEXT ||
										 trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_ENTER ||
										 trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_STAGE_PLAYERS;
			}

			for (const auto& child : pattern->ParentChildren)
			{
				toCheck.push_back(child.strPatternId);
			}

			for (const auto& window : pattern->LogicWindows)
			{
				for (const auto& candidate : window.PatternIds)
				{
					toCheck.push_back(candidate);
				}

				member.bOwnsPlayerMode = member.bOwnsPlayerMode ||
										 window.eKind == BOSS_PATTERN_LOGIC_KIND::POSE_INPUT ||
										 window.eKind == BOSS_PATTERN_LOGIC_KIND::ROULETTE_CARD_MATCH;

				for (const auto* outcomes : {&window.OnSuccess, &window.OnFail, &window.OnTimeout})
				{
					for (const auto& result : *outcomes)
					{
						member.bOwnsPlayerMode =
							member.bOwnsPlayerMode || result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::CLOWN_TRANSFORM;

						if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN ||
							(result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER &&
							 !result.strPatternId.empty()))
						{
							toCheck.push_back(result.strPatternId);
						}
					}
				}
			}

			for (const auto& world : pattern->WorldSequences)
			{
				memberWorlds.insert(world.strInstanceId);
			}
		}

		if (member.bOwnsPlayerMode && ++playerModeOwners > 1u)
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_UNSUPPORTED_PATTERN,
				"Bundle members conflict over shared player/HUD mode");
		}

		for (const auto& world : memberWorlds)
		{
			if (!ownedWorldInstances.insert(world).second)
			{
				return Reject_KoukuTest(
					outResult,
					RESULT::REJECTED_UNSUPPORTED_PATTERN,
					"Bundle members target the same World sequence instance");
			}
		}

		// 복사본에서 각 멤버의 실제 Begin 조건을 검사한다. 전원이 통과한 뒤에만 초기화하고 방에 알린다.
		auto candidate = *boss;

		if (restart && !candidate.strPatternId.empty())
		{
			m_KoukuSaydonBrain.Abort_Pattern(candidate, m_iServerTick);
		}

		if (!m_KoukuSaydonBrain.Begin_Pattern(
				candidate,
				*Find_TestPattern(definitions, member.PatternIds.front()),
				staged.PinnedGameplayRevision,
				member.iNextStartTick,
				status))
		{
			return Reject_KoukuTest(outResult, RESULT::REJECTED_UNSUPPORTED_PATTERN, status);
		}

		staged.Members.push_back(std::move(member));
	}

	// 판단 8. 자식 Scene은 전역 출력 하나를 공유한다. 게시할 때도 Camera와 공통 레인의 소유 시간이 겹치는지 검사한다.
	for (size_t i = 0; i < requestedMembers.size(); ++i)
	{
		for (size_t j = 0; j < i; ++j)
		{
			const auto* left = Find_TestPattern(definitions, staged.Members[i].PatternIds.front());
			const auto* right = Find_TestPattern(definitions, staged.Members[j].PatternIds.front());
			const double leftOffset =
				CKoukuSaydonLogicRuntime::Ticks_FromMs(requestedMembers[i].iStartOffsetMs) * (1000.0 / 30.0);
			const double rightOffset =
				CKoukuSaydonLogicRuntime::Ticks_FromMs(requestedMembers[j].iStartOffsetMs) * (1000.0 / 30.0);

			for (const auto& a : left->SceneProfiles)
			{
				for (const auto& b : right->SceneProfiles)
				{
					if ((std::max)(leftOffset + a.iStartMs, rightOffset + b.iStartMs) <
						(std::min)(leftOffset + a.iStartMs + a.iDurationMs, rightOffset + b.iStartMs + b.iDurationMs))
					{
						return Reject_KoukuTest(
							outResult,
							RESULT::REJECTED_UNSUPPORTED_PATTERN,
							"Bundle members have overlapping Scene Profile ownership");
					}
				}
			}
		}
	}

	if (request.iMarioTestStartStage > 4u || (!request.iMarioTestStartStage && request.iMarioTestSeed) ||
		(request.iMarioTestStartStage && request.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED))
	{
		return Reject_KoukuTest(
			outResult,
			RESULT::REJECTED_UNSUPPORTED_PATTERN,
			"Mario test requires selected entry stage 1..4 and a bounded seed");
	}

	// 판단 9. 마리오 중간 단계 시작 요청은 선택 패턴과 실제 시험 멤버 구성이 그 입장을 허용할 때만 받는다. 일반 패턴 실행에 임의의 시작 스테이지를 붙이지 않는다.
	if (request.iMarioTestStartStage)
	{
		const auto* entry = Find_TestPattern(definitions, request.strPatternId);

		if (!entry || staged.Members.size() != 1u || !CKoukuSaydonLogicRuntime::Has_MarioEntry(*entry) ||
			std::any_of(m_Players.begin(), m_Players.end(), Is_InMarioStage))
		{
			return Reject_KoukuTest(
				outResult,
				RESULT::REJECTED_UNSUPPORTED_PATTERN,
				"Mario test requires one entry pattern (chain root or ENTER_AREA -> MARIO_ENTER) and no player inside Mario");
		}
	}

	// 이전 전투를 비우거나 플레이어를 이동하기 전에 다음 보스 후보를 검증할 수 있다. 실제
	// 입장과 같은 검사를 사용하되 이 단계에서는 요청 처리 기록, 시계, 월드 상태를 확정하지 않는다.
	if (stagedBosses)
	{
		outResult.eResult = RESULT::QUEUED;
		return outResult.eResult;
	}

	if (continueRaid)
	{
		// 같은 레이드에서 다음 Flow Entry로 자동 진행할 때는 실행 세대와 이미 시작한 행의 소유권을 이어받는다.
		staged.Tails = std::move(m_KoukuSaydonPatternTest.Tails);
		staged.WorldPlays = std::move(m_KoukuSaydonPatternTest.WorldPlays);
		staged.SupportSchedule = std::move(m_KoukuSaydonPatternTest.SupportSchedule);
	}
	else
	{
		if (ownsRun)
		{
			Clear_KoukuSaydonPatternTest();
		}

		Cancel_KoukuWorldBodies(); // 새 실행 요청을 명시적으로 수락한 시점에 이전 전투가 남긴 지속 객체를 정리한다.
	}

	if (request.iMarioTestStartStage)
	{
		m_KoukuMario.Set_NextEntryStage(request.iMarioTestStartStage);
	}

	m_KoukuSaydonPatternTest = std::move(staged);

	if (!draftRequest)
	{
		m_pKoukuPublishedProductGeneration = m_KoukuSaydonPatternTest.pProductGeneration;
	}

	if (!continueRaid)
	{
		m_iNextKoukuSaydonPatternTestEpoch =
			Add_ServerTicksSkippingReservedZero(m_iNextKoukuSaydonPatternTestEpoch, 1u);
	}

	const auto& first = m_KoukuSaydonPatternTest.Members.front();
	outResult.eResult = RESULT::QUEUED;
	outResult.iRoomTestEpoch = m_KoukuSaydonPatternTest.iRoomTestEpoch;
	outResult.PinnedGameplayRevision = m_KoukuSaydonPatternTest.PinnedGameplayRevision;
	outResult.iPinnedSourceRevision = m_KoukuSaydonPatternTest.iPinnedSourceRevision;
	outResult.iCommonStartTick = m_KoukuSaydonPatternTest.iCommonStartTick;
	outResult.iBossNetEntityId = first.iBossEntityId;
	outResult.strResolvedPatternId = first.PatternIds.front();
	m_KoukuSaydonPatternTestReceiptBySessionId[sessionId] = {request, outResult, nullopt};

	for (const auto& member : m_KoukuSaydonPatternTest.Members)
	{
		Queue_KoukuSaydonPatternTestLifecycle(
			member.PatternIds.front(),
			0u,
			0u,
			KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING,
			{},
			member.iBossEntityId);
	}

	Broadcast_KoukuBundleState(KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING);

	return outResult.eResult;
}

// 호출 · CGameRoom::Evaluate_KoukuSaydonPatternTest
LostArk::Server::SERVER_WORLD_ENTITY* CGameRoom::Find_KoukuSaydonArenaBoss(
	const string& placementId, const string& archetypeId)
{
	auto found = m_WorldEntities.begin();

	for (; found != m_WorldEntities.end(); ++found)
	{
		const SERVER_WORLD_ENTITY& entity = *found;

		if (CKoukuSaydonBrain::Is_ArenaBoss(m_eWorldId, entity) && entity.strPlacementId == placementId &&
			entity.strArchetypeId == archetypeId)
		{
			break;
		}
	}

	return m_WorldEntities.end() == found ? nullptr : &*found;
}

// 주요 호출 · CGameRoom::Evaluate_KoukuSaydonPatternTest, CGameRoom::Queue_KoukuSaydonPatternTestLifecycle
LostArk::Server::CGameRoom::KOUKUSAYDON_PATTERN_TEST_MEMBER* CGameRoom::Find_KoukuTestMember(
	const LostArk::Shared::NET_ENTITY_ID bossId, const uint32_t patternSequence)
{
	for (auto& member : m_KoukuSaydonPatternTest.Members)
	{
		// 판단 1. 진행 멤버는 보스 ID뿐 아니라 요청한 패턴 회차와 다른 선택 조건까지 일치해야 한다. 같은 개체의 이전 실행을 찾지 않게 한다.
		if (member.iBossEntityId == bossId && (!patternSequence || member.iPatternSequence == patternSequence) &&
			(!patternSequence || member.LogicLedger.Is_Active()))
		{
			return &member;
		}
	}

	if (patternSequence)
	{
		for (auto& tail : m_KoukuSaydonPatternTest.Tails)
		{
			if (tail.pOwner->iNetEntityId == bossId && tail.pOwner->iPatternSequence == patternSequence)
			{
				return &tail.Member;
			}
		}
	}

	return nullptr;
}

// 주요 호출 · CGameRoom::Apply_DebugKoukuHudMode(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Apply_DebugMadnessForm(GameRoom_KoukuPlayerCommands.cpp)
LostArk::Server::KOUKUSAYDON_LOGIC_LEDGER* CGameRoom::Active_KoukuPlayerLedger()
{
	for (auto& member : m_KoukuSaydonPatternTest.Members)
	{
		// 판단 1. 여러 패턴 실행 중 실제로 플레이어 모드를 소유하고 활성인 장부를 고른다. 보조 연출의 장부가 광기나 모드 상태를 덮지 않게 한다.
		if (member.LogicLedger.Is_Active() && member.bOwnsPlayerMode)
		{
			return &member.LogicLedger;
		}
	}

	for (auto& tail : m_KoukuSaydonPatternTest.Tails)
	{
		if (tail.Member.LogicLedger.Is_Active() && tail.Member.bOwnsPlayerMode)
		{
			return &tail.Member.LogicLedger;
		}
	}

	// 판단 2. 실행 멤버가 하나뿐이면 그 멤버의 활성 논리 장부를 바로 고를 수 있다. 비활성 장부는 개인 기믹의 상태 원본으로 돌려주지 않는다.
	if (m_KoukuSaydonPatternTest.Members.size() == 1u)
	{
		auto& ledger = m_KoukuSaydonPatternTest.Members.front().LogicLedger;

		if (ledger.Is_Active())
		{
			return &ledger;
		}

		for (auto& tail : m_KoukuSaydonPatternTest.Tails)
		{
			if (tail.Member.LogicLedger.Is_Active())
			{
				return &tail.Member.LogicLedger;
			}
		}
	}

	return nullptr;
}

// 주요 호출 · CGameRoom::Build_KoukuBundleState, CGameRoom::Commit_KoukuMarioEntries
const LostArk::Server::CGameplayCatalog* CGameRoom::Resolve_KoukuProductCatalog() const noexcept
{
	const auto& run = m_KoukuSaydonPatternTest;

	if (!run.iRoomTestEpoch && run.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
	{
		return nullptr;
	}

	const auto* product =
		run.pProductGeneration ? run.pProductGeneration.get() : m_GameplayCatalog.Resolve(run.PinnedGameplayRevision);

	return product && CKoukuSaydonBrain::Resolve_ProductSourceRevision(*product) == run.iPinnedSourceRevision ? product
																											  : nullptr;
}

size_t CGameRoom::Remove_ExpiredSupport(vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, const uint32_t serverTick)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& support = *it;

		// 판단 1. 종료 틱에 닿은 발판만 목록에서 제외한다. 같은 방의 다른 진행 중인 지지면은 유지한다.
		if (Has_ReachedServerTick(serverTick, support.iEndTick))
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

size_t CGameRoom::Remove_MemberSurfaces(
	vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, KOUKUSAYDON_PATTERN_TEST_MEMBER& member)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& support = *it;

		// 판단 1. 멤버 ID로 그 멤버가 소유한 지지면만 제거한다. 같은 기믹의 다른 멤버가 아직 사용하는 발판은 남긴다.
		if (support.strMemberId == member.strMemberId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

size_t CGameRoom::Remove_TestTriggers(vector<KOUKU_PENDING_MECHANIC_TRIGGER>& entries, SERVER_WORLD_ENTITY*& boss)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& trigger = *it;

		// 판단 1. 종료한 테스트 보스의 엔티티 번호를 가진 트리거만 제거한다. 다른 보스 테스트의 예약을 함께 취소하지 않는다.
		if (trigger.iBossEntityId == boss->iNetEntityId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

auto CGameRoom::Find_StartingPattern(const vector<BOSS_PATTERN_DEFINITION>& entries, auto& start)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& row = *it;

		if (row.strPatternId == start.live->strPatternId)
		{
			return it;
		}
	}

	return std::end(entries);
}

// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp), CGameRoom::Update_SupportBeforePlayers(GameRoom_FixedTick.cpp)
void CGameRoom::Prepare_KoukuTestTick(const uint32_t serverTick)
{
	auto& run = m_KoukuSaydonPatternTest;

	if (run.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
	{
		return;
	}

	const auto* catalog = Resolve_KoukuProductCatalog();

	if (!catalog || CKoukuSaydonBrain::Resolve_ProductSourceRevision(*catalog) != run.iPinnedSourceRevision)
	{
		m_strStatus = "KoukuSaydon pinned run generation is unavailable";
		Clear_KoukuSaydonPatternTest();
		return;
	}

	// 번들 멤버 시작 전의 검증용 사본과 적용 대상 엔티티를 연결한다. 준비한 상태를 어느 멤버에 확정할지 보관한다.
	struct START final
	{
		SERVER_WORLD_ENTITY* live;
		SERVER_WORLD_ENTITY staged;
		KOUKUSAYDON_PATTERN_TEST_MEMBER* member;
		KOUKUSAYDON_LOGIC_LEDGER ledger;
	};

	vector<START> starts;
	auto supportSchedule = run.SupportSchedule;

	Remove_ExpiredSupport(supportSchedule, serverTick);

	for (auto& member : run.Members)
	{
		SERVER_WORLD_ENTITY* boss = nullptr;

		for (auto& entity : m_WorldEntities)
		{
			if (entity.iNetEntityId == member.iBossEntityId)
			{
				boss = &entity;
				break;
			}
		}

		if (!boss || !boss->iCurrentHp || boss->eAction == SERVER_ENTITY_ACTION::DEAD ||
			!CKoukuSaydonBrain::Is_ArenaBoss(m_eWorldId, *boss))
		{
			m_strStatus = "KoukuSaydon admitted participant died or disappeared";
			Clear_KoukuSaydonPatternTest();
			return;
		}

		// 판단 1. 체인 root는 자식 사이에도 판정하지만, 종료한 일반 진입 창은 새 접촉을 만들지 않는다.
		// 그 창의 마지막 tick에 이미 예약된 entry는 아래 room commit이 한 번만 판정한다.
		if (!member.bCompletionChainAwaitingReturn || member.bCompletionChainStarted)
		{
			Update_KoukuMarioEntry(member, serverTick);
		}

		if (member.bMarioSoloReturnRequired && !member.bCompletionChainSuccessQueued)
		{
			const auto entrant = m_Players.find(member.iMarioEntrantPlayerId);
			const bool disconnected = entrant == m_Players.end() ||
									  entrant->second.iSessionId != member.iMarioEntrantSessionId ||
									  entrant->second.iNetEntityId != member.iMarioEntrantNetEntityId;

			if (disconnected)
			{
				m_strStatus = "Mario solo entrant disconnected before phase 2";
				Clear_KoukuSaydonPatternTest(false, m_strStatus);
				return;
			}

			if (!entrant->second.iCurrentHp || entrant->second.eAction == PLAYER_ACTION_STATE::DEAD)
			{
				// 사망한 입장자는 복귀할 수 없지만 2단계는 저작된 재생 길이까지 진행한다.
				member.bMarioSoloReturnRequired = false;
				m_strStatus = "Mario solo entrant died; phase 2 continues after phase 1";
			}
		}

		// 직전 틱에 접수한 입장은 이 시점에 반영됐으므로 관문 조건에 포함한다.
		if (member.bCompletionChainAwaitingReturn)
		{
			// 부모 패턴의 입장이 성립하면 다음 틱 경계에서 1단계를 끝낸다.
			// 남은 자식과 피격 판정을 정리한 뒤에 2단계를 열거나 개인 구역 복귀를 기다린다.
			if (member.bMarioEntryConsumed && !member.bCompletionChainStarted && !boss->strPatternId.empty())
			{
				const auto completedPattern = boss->strPatternId;
				const auto sequence = boss->iPatternSequence, stage = boss->iPatternStageIndex;

				Stop_KoukuWorldOwner(member.strMemberId);

				Remove_MemberSurfaces(supportSchedule, member);
				m_CombatObjectRuntime.Cancel_Source(boss->iNetEntityId);

				Remove_TestTriggers(m_PendingKoukuMechanicTriggers, boss);
				(void)Release_PlayerAttachments(boss->iNetEntityId, 0.f, 0u, false, 0u, serverTick);
				Clear_KoukuPlayerTargets(*boss, member.LogicLedger);
				CKoukuSaydonLogicRuntime::Discard(member.LogicLedger, m_Players, boss);
				m_KoukuSaydonBrain.Complete_Pattern(*boss, serverTick);
				Queue_KoukuSaydonPatternTestLifecycle(
					completedPattern,
					sequence,
					stage,
					KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PATTERN_COMPLETED,
					{},
					boss->iNetEntityId);
			}

			Queue_KoukuCompletionChainSuccess(member, serverTick);

			if (run.Members.empty() || run.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
			{
				return;
			}
		}

		if (member.bCompleted || member.ePhase != KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING ||
			!Has_ReachedServerTick(serverTick, member.iNextStartTick))
		{
			continue;
		}

		string status;
		const auto* pattern =
			CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, member.PatternIds[member.iPatternIndex], status);
		START start{boss, *boss, &member, {}};

		if (!pattern || !Is_KoukuBossMotionNavigable(*pattern, m_ServerNavigation) ||
			(pattern->bResetBossToSpawn &&
			 (!m_ServerNavigation.Is_PointWalkableExact(boss->fSpawnPositionX, boss->fSpawnPositionZ) ||
			  !std::isfinite(boss->fSpawnPositionY))) ||
			!m_KoukuSaydonBrain
				 .Begin_Pattern(start.staged, *pattern, run.PinnedGameplayRevision, member.iNextStartTick, status))
		{
			m_strStatus = status.empty() ? "KoukuSaydon scheduled member could not begin" : status;
			Clear_KoukuSaydonPatternTest();
			return;
		}

		// 판단 2. 스폰 복귀 옵션을 가진 패턴만 실행 후보 위치를 보스의 생성 위치로 되돌린다. 현재 위치에서 이어가는 다른 패턴까지 원점으로 옮기지 않는다.
		if (pattern->bResetBossToSpawn)
		{
			start.staged.fPositionX = boss->fSpawnPositionX;
			start.staged.fPositionY = boss->fSpawnPositionY;
			start.staged.fPositionZ = boss->fSpawnPositionZ;
			SERVER_NAV_POINT spawnGround;

			if (!m_ServerNavigation.Get_RuntimeSupportSurfaces().empty() &&
				m_ServerNavigation.Sample_Position(boss->fSpawnPositionX, boss->fSpawnPositionZ, spawnGround))
			{
				start.staged.fPositionY = (std::max)(start.staged.fPositionY, spawnGround.y);
			}

			if (pattern->ResetBossYawDegrees)
			{
				start.staged.fYawDegrees = *pattern->ResetBossYawDegrees;
			}
		}

		if (!Commit_BossPatternPlayerStageActions(
				start.staged,
				*catalog,
				pattern->strPatternId,
				pattern->Stages.front().strActionId,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
				member.iNextStartTick,
				0u))
		{
			m_strStatus = "KoukuSaydon initial target selection failed";
			Clear_KoukuSaydonPatternTest();
			return;
		}

		CKoukuSaydonLogicRuntime::Build(*pattern, start.staged, member.iNextStartTick, start.ledger);

		for (const auto& cue : pattern->WorldSequences)
		{
			const auto cueStart = Add_ServerTicksSkippingReservedZero(
				member.iNextStartTick,
				CKoukuSaydonLogicRuntime::Ticks_FromMs(cue.iStartMs));

			for (const auto& window : cue.SupportWindows)
			{
				KOUKU_SCHEDULED_SUPPORT_SURFACE support;
				support.strMemberId = member.strMemberId;
				support.iStartTick = Add_ServerTicksSkippingReservedZero(cueStart, window.iStartOffsetTicks);
				support.iEndTick = Add_ServerTicksSkippingReservedZero(cueStart, window.iEndOffsetTicks);
				support.Surface.strOwnerKey = std::to_string(run.iRoomTestEpoch) + "/" + member.strMemberId + "/" +
											  std::to_string(start.staged.iPatternSequence) + "/" + cue.strOccurrenceId;
				support.Surface.fCenterX = window.fCenterX + cue.fPositionOffsetX +
										   (cue.bAnchorBossSpawn ? boss->fSpawnPositionX - cue.fAnchorPositionX : 0.f);
				support.Surface.fCenterZ = window.fCenterZ + cue.fPositionOffsetZ +
										   (cue.bAnchorBossSpawn ? boss->fSpawnPositionZ - cue.fAnchorPositionZ : 0.f);
				support.Surface.fHeightY = window.fHeightY + cue.fPositionOffsetY +
										   (cue.bAnchorBossSpawn ? boss->fSpawnPositionY - cue.fAnchorPositionY : 0.f);
				support.Surface.fRadiusM = window.fRadiusM;
				supportSchedule.push_back(std::move(support));
			}
		}

		if (supportSchedule.size() > 2048u)
		{
			m_strStatus = "KoukuSaydon support schedule capacity exceeded";
			Clear_KoukuSaydonPatternTest();
			return;
		}

		starts.push_back(std::move(start));
	}

	run.SupportSchedule = std::move(supportSchedule);

	// 이번 틱에 등장할 액터를 모두 반영한 뒤 각 멤버의 판정·방송·첫 Stage 진행을 허용한다.
	for (auto& start : starts)
	{
		*start.live = std::move(start.staged);
		start.member->LogicLedger = std::move(start.ledger);

		const auto* root = catalog->Find_BossPatterns(start.live->strEncounterId);

		const auto definition =
			root ? Find_StartingPattern(*root, start) : vector<BOSS_PATTERN_DEFINITION>::const_iterator{};

		if (root && definition != root->end() && CKoukuSaydonLogicRuntime::Has_MarioEntry(*definition))
		{
			// 요청이 시험용 시작 단계를 지정하면 그 값을 쓴다. 나머지 경우에는 현재 단계 카운터보다 저작 데이터의 단계를 우선한다.
			const auto* authored = CKoukuSaydonLogicRuntime::Find_MarioEntryResult(*definition);
			const bool testFixture = m_KoukuSaydonPatternTest.Request.iMarioTestStartStage != 0u;
			start.member->MarioEntryAnchor = *start.live;
			start.member->strMarioEntryPatternId = start.live->strPatternId;
			start.member->iMarioEntryStartTick = start.live->iPatternStartTick;
			start.member->iMarioEntryStage =
				(!testFixture && authored && authored->iMarioEntryStage >= 1u && authored->iMarioEntryStage <= 4u)
					? authored->iMarioEntryStage
					: m_KoukuMario.Get_NextEntryStage();
			start.member->bMarioEntryConsumed = false;
			start.member->bMarioSoloReturnRequired = false;
			start.member->iMarioEntrantPlayerId = 0u;
			start.member->iMarioEntrantSessionId = INVALID_SESSION_ID;
			start.member->iMarioEntrantNetEntityId = INVALID_NET_ENTITY_ID;
			start.member->bMarioReturnCompleted = false;
			start.member->bCompletionChainStarted = !definition->ParentChildren.empty();
			start.member->bCompletionChainAwaitingReturn = false;
			start.member->bCompletionChainSuccessQueued = false;
			start.member->strCompletionChainSuccessPatternId = authored ? authored->strPatternId : string{};
		}

		start.member->iPatternSequence = start.live->iPatternSequence;
		start.member->ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE;
		run.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE;
	}

	for (const auto& start : starts)
	{
		Queue_KoukuSaydonPatternTestLifecycle(
			start.live->strPatternId,
			start.live->iPatternSequence,
			start.live->iPatternStageIndex,
			KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE,
			{},
			start.live->iNetEntityId);
	}

	if (!starts.empty())
	{
		Broadcast_KoukuBundleState(KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE);
	}
}

size_t CGameRoom::Remove_ExpiredWorldPlays(
	vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY>& entries, const uint32_t serverTick)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& play = *it;

		// 판단 1. 파괴될 때까지 유지하는 월드 연출은 지정 시간이 지나도 남긴다. 유한한 길이가 있는 일반 재생만 기한 경과로 정리한다.
		if (!play.bUntilDestroyed && play.iDurationMs &&
			CKoukuSaydonLogicRuntime::Has_ReachedTick(
				serverTick,
				CKoukuSaydonLogicRuntime::Add_Ticks(
					play.iStartTick,
					CKoukuSaydonLogicRuntime::Ticks_FromMs(play.iDurationMs))))
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
void CGameRoom::Update_KoukuPatternTails(const uint32_t serverTick)
{
	auto& run = m_KoukuSaydonPatternTest;

	Remove_ExpiredWorldPlays(run.WorldPlays, serverTick);

	if (run.Tails.empty())
	{
		return;
	}

	const auto* product = Resolve_KoukuProductCatalog();
	const auto* base = m_GameplayCatalog.Resolve(run.PinnedGameplayRevision);

	if (!product || !base)
	{
		Clear_KoukuSaydonPatternTest(false, "Row tail lost its pinned catalog");
		return;
	}

	for (auto it = run.Tails.begin(); it != run.Tails.end();)
	{
		auto& tail = *it;

		if (tail.iLastUpdateTick == serverTick)
		{
			++it;
			continue;
		}

		if (tail.iEndTick && CKoukuSaydonLogicRuntime::Has_ReachedTick(tail.iLastUpdateTick, tail.iEndTick))
		{
			Clear_KoukuPlayerTargets(*tail.pOwner, tail.Member.LogicLedger);
			CKoukuSaydonLogicRuntime::Discard(tail.Member.LogicLedger, m_Players, tail.pOwner.get());
			it = run.Tails.erase(it);
			continue;
		}

		auto live = m_WorldEntities.begin();

		for (; live != m_WorldEntities.end(); ++live)
		{
			const auto& boss = *live;

			if (boss.iNetEntityId == tail.pOwner->iNetEntityId && boss.iCurrentHp > 0u)
			{
				break;
			}
		}

		if (live == m_WorldEntities.end())
		{
			Clear_KoukuSaydonPatternTest(false, "Row tail owner died or disappeared");
			return;
		}

		string status;
		const auto* pattern = CKoukuSaydonBrain::Find_AnimationOnlyPattern(*product, tail.pOwner->strPatternId, status);

		if (!pattern)
		{
			Clear_KoukuSaydonPatternTest(false, "Row tail lost its source pattern");
			return;
		}

		tail.iLastUpdateTick = serverTick;
		// BOSS_CURRENT는 실제 몸체를 따라간다. 식별자와 시계, Spawn·Stage 원점은 진입 때 확정한 값을 유지한다.
		tail.pOwner->fPositionX = live->fPositionX;
		tail.pOwner->fPositionY = live->fPositionY;
		tail.pOwner->fPositionZ = live->fPositionZ;
		tail.pOwner->fYawDegrees = live->fYawDegrees;
		tail.pOwner->iCurrentHp = live->iCurrentHp;

		// 판단 1. 이전 Parent가 시작한 빙고 보드는 종료 틱 없이 유지한다. 입장 트리거는
		// 이미 한 번 처리했으므로 새 액터와 Logic은 자식 패턴에서만 진행한다.
		if (!tail.iEndTick)
		{
			++it;
			continue;
		}

		KOUKUSAYDON_LOGIC_OUTPUT output;
		CKoukuSaydonLogicRuntime::Update(
			*tail.pOwner,
			*pattern,
			tail.Member.LogicLedger,
			m_Players,
			*base,
			product->Find_KoukuMadnessPolicy(tail.pOwner->strEncounterId),
			serverTick,
			m_TickDamageEvents,
			output,
			&m_ServerNavigation,
			&m_ServerCollisionSystem);
		Update_KoukuPlayerTargets(*tail.pOwner, *pattern, tail.Member.LogicLedger, *base, serverTick);
		// 끝난 패턴의 잔여 결과는 다음 행을 예약할 수 있다. 새로 시작한 액터 패턴을 완료 처리할 권한은 없다.
		output.bEndPatternEarly = false;
		(void)Apply_KoukuLogicOutput(output, *tail.pOwner, serverTick);
		++it; // 방에 예약한 출력이 반영될 때까지 마지막 틱을 유지한다.
	}
}

// 주요 호출 · CGameRoom::Predict_GuideContactRisk(GameRoom_GuideThreat.cpp), CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp)
LostArk::Server::SERVER_WORLD_ENTITY* CGameRoom::Find_KoukuOccurrenceOwner(
	const LostArk::Shared::NET_ENTITY_ID bossId, const uint32_t patternSequence)
{
	auto live = m_WorldEntities.begin();

	for (; live != m_WorldEntities.end(); ++live)
	{
		const auto& value = *live;

		// 판단 1. 같은 네트워크 번호의 보스가 실제로 살아 있어야 현재 발생의 소유자가 될 수 있다. 이미 죽은 보스의 참조를 새 발생에 주지 않는다.
		if (value.iNetEntityId == bossId && value.iCurrentHp > 0u)
		{
			break;
		}
	}

	if (live == m_WorldEntities.end())
	{
		return nullptr;
	}

	if (live->iPatternSequence == patternSequence && !live->strPatternId.empty())
	{
		return &*live;
	}

	for (auto& tail : m_KoukuSaydonPatternTest.Tails)
	{
		if (tail.pOwner->iNetEntityId == bossId && tail.pOwner->iPatternSequence == patternSequence)
		{
			tail.pOwner->fPositionX = live->fPositionX;
			tail.pOwner->fPositionY = live->fPositionY;
			tail.pOwner->fPositionZ = live->fPositionZ;
			tail.pOwner->fYawDegrees = live->fYawDegrees;
			tail.pOwner->iCurrentHp = live->iCurrentHp;
			return tail.pOwner.get();
		}
	}

	return nullptr;
}

bool CGameRoom::Is_ExpiredOwner(const weak_ptr<SERVER_WORLD_ENTITY>& owner)
{
	return owner.expired();
}

// 호출 · CGameRoom::Update_KoukuSaydonBoss
bool CGameRoom::Retain_KoukuPatternTail(
	KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
	const SERVER_WORLD_ENTITY& sourceOwner,
	const BOSS_PATTERN_DEFINITION& pattern,
	const uint32_t serverTick)
{
	using Clock = CKoukuSaydonLogicRuntime;
	uint64_t durationMs = 0u;

	for (const auto& stage : pattern.Stages)
	{
		durationMs += stage.iDurationMs;
	}

	durationMs = (std::max)(durationMs, uint64_t(pattern.iTimelineDurationMs));

	const auto deadline =
		Clock::Add_Ticks(sourceOwner.iPatternStartTick, Clock::Ticks_FromMs(static_cast<uint32_t>(durationMs)));

	// 판단 1. 패턴 꼬리의 마지막 유효 틱과 그 이후를 구분한다. 아직 마지막 판정을 낼 수 있는 틱은 유지하고 그 뒤에는 이력을 보관하지 않는다.
	if (Clock::Has_ReachedTick(serverTick, deadline) && serverTick != deadline)
	{
		return false;
	}

	KOUKU_PATTERN_TAIL tail;
	tail.pOwner = std::make_shared<SERVER_WORLD_ENTITY>(sourceOwner);
	tail.pOwner->KoukuRetainedLogicOwners.clear();
	tail.Member = member;
	tail.iEndTick = pattern.strParentLoopStartOccurrenceId.empty() ? deadline : 0u;
	tail.iLastUpdateTick = serverTick;

	for (auto& live : m_WorldEntities)
	{
		if (live.iNetEntityId == sourceOwner.iNetEntityId)
		{
			std::erase_if(live.KoukuRetainedLogicOwners, Is_ExpiredOwner);
			live.KoukuRetainedLogicOwners.push_back(tail.pOwner);
			// 완료된 occurrence의 플래그를 정리해 다음 Pattern이 자체 플래그로 시작하게 한다.
			(void)CBossCombatRuntime::Set_Flag(live.BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE, false);
			live.bKoukuShieldActive = false;
			live.fKoukuShieldArcDegrees = 0.f;
			live.KoukuShieldRegions.clear();
			live.iKoukuItemStaggerMaximum = 0u;
			live.iKoukuItemStaggerCredit = 0u;
			live.iKoukuDamageReductionWindows = 0u;
			break;
		}
	}

	tail.Member.LogicLedger = std::move(member.LogicLedger);
	member.LogicLedger = {};
	m_KoukuSaydonPatternTest.Tails.push_back(std::move(tail));

	return true;
}

// 호출 · CGameRoom::Update_KoukuSaydonBoss
bool CGameRoom::Start_KoukuParentSequence(
	KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const uint32_t serverTick)
{
	// 판단 1. 부모에 자식 목록이 없거나 이미 순서를 시작했으면 새 실행을 만들 수 없다. 진입 콜백이 반복돼도 자식들이 두 번 출발하지 않는다.
	if (pattern.ParentChildren.empty() || member.bParentSequenceStarted)
	{
		return false;
	}

	const auto* catalog = Resolve_KoukuProductCatalog();

	if (!catalog)
	{
		return false;
	}

	const bool looping = !pattern.strParentLoopStartOccurrenceId.empty();
	uint32_t introMs = 0u;

	if (!looping)
	{
		introMs = CKoukuSaydonBrain::Parent_SequenceIntroMs(pattern);

		if (CKoukuSaydonBrain::Pattern_ElapsedMs(boss, serverTick) < introMs)
		{
			return false;
		}
	}

	const auto first = member.iPatternIndex + 1u;
	vector<string> ids;
	vector<uint32_t> waits;
	string status;

	for (size_t i = 0u; i < pattern.ParentChildren.size(); ++i)
	{
		const auto& entry = pattern.ParentChildren[i];
		const auto* child = CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, entry.strPatternId, status);

		if (!child)
		{
			return false; // 진입 시 참조를 따라 필요한 전체 정의를 검증하고 해당 실행에 고정한다.
		}

		uint32_t stageMs = 0u;

		for (const auto& stage : child->Stages)
		{
			stageMs += stage.iDurationMs;
		}

		const auto nextStart = i + 1u < pattern.ParentChildren.size() ? pattern.ParentChildren[i + 1u].iStartMs
																	  : pattern.iTimelineDurationMs;
		const auto after = nextStart - entry.iStartMs - (std::min)(stageMs, entry.iDurationMs);
		ids.push_back(entry.strPatternId);
		waits.push_back((std::max)(1u, CKoukuSaydonLogicRuntime::Ticks_FromMs(after)));

		if (entry.strOccurrenceId == pattern.strParentLoopStartOccurrenceId)
		{
			member.iParentLoopIndex = first + i;
		}
	}

	member.TransitionTicks.resize(member.PatternIds.size(), 1u);
	member.PatternIds.insert(member.PatternIds.begin() + first, ids.begin(), ids.end());
	member.TransitionTicks.insert(member.TransitionTicks.begin() + first, waits.begin(), waits.end());
	member.TransitionTicks[member.iPatternIndex] =
		(std::max)(1u,
				   CKoukuSaydonLogicRuntime::Ticks_FromMs(
					   pattern.ParentChildren.front().iStartMs -
					   (std::min)(introMs, pattern.ParentChildren.front().iStartMs)));

	for (size_t i = 0; i < waits.size(); ++i)
	{
		member.TransitionTicks[first + i] = waits[i];
	}

	member.iParentLastIndex = first + ids.size() - 1u;
	member.bParentSequenceStarted = true;
	member.bParentSequenceLoops = looping;

	if (!looping)
	{
		member.bCompletionChainStarted = true;
		member.iCompletionChainFirstIndex = first;
		member.iCompletionChainCount = static_cast<uint32_t>(ids.size());
		member.iCompletionChainCompleted = 0u;
		member.bCompletionChainAwaitingReturn = false;
	}

	m_KoukuSaydonBrain.Complete_Pattern(boss, serverTick);

	return true;
}

// 호출 · CGameRoom::Update_KoukuSaydonBoss
bool CGameRoom::Start_KoukuCompletionChain(
	KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const uint32_t serverTick)
{
	if (member.bCompletionChainStarted)
	{
		return false;
	}

	for (const auto& window : pattern.LogicWindows)
	{
		if (window.eKind != BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT ||
			!CKoukuSaydonLogicRuntime::Has_ReachedTick(
				serverTick,
				CKoukuSaydonLogicRuntime::Add_Ticks(
					boss.iPatternStartTick,
					CKoukuSaydonLogicRuntime::Ticks_FromMs(window.iStartMs))))
		{
			continue;
		}

		auto candidates = window.PatternIds;
		const auto& request = m_KoukuSaydonPatternTest.Request;
		mt19937 random(request.iMarioTestStartStage ? request.iMarioTestSeed : m_KoukuMario.Draw_PatternSeed());

		// 판단 1. 같은 테스트 시드가 STL 구현에 따라 달라지지 않도록 Fisher–Yates 교환 인덱스를 명시적인 나머지 연산으로 구한다.
		for (size_t i = candidates.size(); i > 1u; --i)
		{
			std::swap(candidates[i - 1u], candidates[random() % i]);
		}

		candidates.resize(window.iCompletionCount);

		const size_t insertAt = member.iPatternIndex + 1u;
		member.PatternIds.insert(member.PatternIds.begin() + insertAt, candidates.begin(), candidates.end());
		member.TransitionTicks.insert(member.TransitionTicks.begin() + member.iPatternIndex, candidates.size(), 1u);
		member.iCompletionChainFirstIndex = insertAt;
		member.iCompletionChainCount = window.iCompletionCount;
		member.iCompletionChainCompleted = 0u;
		member.strCompletionChainSuccessPatternId =
			window.OnSuccess.empty() ? string{} : window.OnSuccess.front().strPatternId;
		member.bCompletionChainStarted = true;
		std::cout << "[MarioPatternChain] stage=" << static_cast<unsigned>(member.iMarioEntryStage)
				  << " count=" << candidates.size();

		for (const auto& id : candidates)
		{
			std::cout << " " << id;
		}

		std::cout << '\n';
		m_KoukuSaydonBrain.Complete_Pattern(boss, serverTick);
		return true;
	}

	return false;
}

// 호출 · CGameRoom::Prepare_KoukuTestTick, CGameRoom::Update_KoukuSaydonBoss
void CGameRoom::Update_KoukuMarioEntry(KOUKUSAYDON_PATTERN_TEST_MEMBER& member, const uint32_t serverTick)
{
	// 판단 1. 입장 앵커와 유효한 마리오 단계가 있고 아직 사용하지 않은 진입만 처리한다. 같은 단계 이동을 뒤 틱에서 다시 실행하지 않는다.
	if (!member.MarioEntryAnchor || member.bMarioEntryConsumed || member.iMarioEntryStage < 1u ||
		member.iMarioEntryStage > 4u)
	{
		return;
	}

	const auto* catalog = Resolve_KoukuProductCatalog();
	string status;
	const auto* root =
		catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, member.strMarioEntryPatternId, status)
				: nullptr;

	if (!root)
	{
		return;
	}

	const uint32_t age = serverTick >= member.iMarioEntryStartTick
							 ? serverTick - member.iMarioEntryStartTick
							 : (numeric_limits<uint32_t>::max)() - member.iMarioEntryStartTick + serverTick;

	// 저작 데이터의 입장 마감은 Parent나 자식 패턴의 종료 시각과 독립적으로 처리한다.
	const bool honorWindowEnd = true;

	// 판단 2. 입장 제한 시간을 존중하는 흐름은 루트 패턴의 실제 창 끝과 실패 결과를 찾는다. 고정 상수로 입장 시한을 추정하지 않는다.
	if (honorWindowEnd)
	{
		uint32_t lastEnd = 0u;
		const BOSS_PATTERN_LOGIC_WINDOW* failure = nullptr;

		for (const auto& window : root->LogicWindows)
		{
			if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && window.OnSuccess.size() == 1u &&
				window.OnSuccess.front().eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER)
			{
				lastEnd =
					(std::max)(lastEnd, CKoukuSaydonLogicRuntime::Ticks_FromMs(window.iStartMs + window.iDurationMs));

				if (!window.OnTimeout.empty())
				{
					failure = &window;
				}
			}
		}

		// 판단 2-1. 마지막 창 시각이 지났고 실패 처리가 정의돼 있어야 입장 앵커를 비운다. 해당 시각 이전에는 다음 틱에 참가자가 입장할 수 있다.
		if (lastEnd && age >= lastEnd && failure)
		{
			const auto anchor = *member.MarioEntryAnchor;
			member.MarioEntryAnchor.reset();

			for (auto& [id, player] : m_Players)
			{
				if (player.Is_Human() && player.iCurrentHp)
				{
					for (const auto& result : failure->OnTimeout)
					{
						CKoukuSaydonLogicRuntime::Apply_Result(
							player,
							result,
							anchor,
							*catalog,
							nullptr,
							serverTick,
							m_TickDamageEvents);
					}
				}
			}

			m_strStatus = "Mario entry timed out; the authored raid failure was applied";
			return;
		}
	}

	for (auto& [id, player] : m_Players)
	{
		uint8_t matchedStage = 0u;

		if (!CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(
				*root,
				*member.MarioEntryAnchor,
				player,
				age,
				honorWindowEnd,
				&matchedStage))
		{
			continue;
		}

		const auto stage = m_KoukuSaydonPatternTest.Request.iMarioTestStartStage || !matchedStage
							   ? member.iMarioEntryStage
							   : matchedStage;

		if (m_KoukuMario.Try_QueueEntry({member.strMemberId, id, member.iMarioEntryStartTick, stage}))
		{
			break;
		}
	}
}

bool CGameRoom::Is_AvailableMarioPlayer(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& row)
{
	return row.second.Is_Human() && row.second.iCurrentHp && row.second.isCombatReady;
}

bool CGameRoom::Is_MarioEntryComplete(const KOUKUSAYDON_PATTERN_TEST_MEMBER& row)
{
	return row.bCompleted;
}

// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp), CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp)
void CGameRoom::Commit_KoukuMarioEntries()
{
	for (const auto& entry : m_KoukuMario.Get_PendingEntries())
	{
		auto found = m_KoukuSaydonPatternTest.Members.begin();

		for (; found != m_KoukuSaydonPatternTest.Members.end(); ++found)
		{
			const auto& row = *found;

			if (row.strMemberId == entry.strMemberId && row.iMarioEntryStartTick == entry.iRootStartTick)
			{
				break;
			}
		}

		const auto player = m_Players.find(entry.iPlayerId);

		if (found == m_KoukuSaydonPatternTest.Members.end() || !found->MarioEntryAnchor || found->bMarioEntryConsumed ||
			player == m_Players.end())
		{
			continue;
		}

		// 판단 1. 마리오 입장 조건을 만족하지 못한 참가자는 이번 틱에 승인하지 않는다. 같은 실패가 매 틱 반복될 수 있어 지연 진단은 일정 틱 간격으로만 남긴다.
		if (!Enter_MarioFromPattern(player->second, entry.iStage ? entry.iStage : found->iMarioEntryStage))
		{
			if ((m_iServerTick % 30u) == 0u)
			{
				std::cout << "[MarioEntryDeferred] player=" << entry.iPlayerId << " tick=" << m_iServerTick
						  << " hp=" << player->second.iCurrentHp << " ready=" << player->second.isCombatReady
						  << " action=" << static_cast<unsigned>(player->second.eAction)
						  << " attachment=" << player->second.iAttachmentOwnerNetEntityId
						  << " bind=" << player->second.bPatternBound << " reason=" << m_strStatus << '\n';
			}

			continue;
		}

		auto& member = *found;

		if (entry.iStage)
		{
			member.iMarioEntryStage = entry.iStage;
		}

		// 판단 2. 연쇄 성공 패턴 ID와 제품 카탈로그를 모두 확보해야 그 후속 기믹을 확인한다. 식별자가 없는 실행에 임의의 성공 패턴을 붙이지 않는다.
		if (const auto* catalog = Resolve_KoukuProductCatalog();
			catalog && !member.strCompletionChainSuccessPatternId.empty())
		{
			string status;

			// 판단 2-1. 후속 단계가 애니메이션 전용으로 확인됐으면 그 단계의 트리거를 순회한다. 같은 이름의 일반 전투 패턴에서 마리오 입장 조건을 가져오지 않는다.
			if (const auto* phase = CKoukuSaydonBrain::Find_AnimationOnlyPattern(
					*catalog,
					member.strCompletionChainSuccessPatternId,
					status))
			{
				for (const auto& trigger : phase->MechanicTriggers)
				{
					if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::MARIO_PHASE2_PLAYERS)
					{
						player->second.MarioReturnPosition =
							array<float, 3u>{trigger.fTeleportX, trigger.fTeleportY, trigger.fTeleportZ};
						break;
					}
				}
			}
		}

		member.bMarioEntryConsumed = true;

		// 판단 3. 연쇄에 속하지 않은 멤버가 이미 패턴 사이에 있으면 이번 틱에 진입
		// 패턴이 끝난 것이다. 마지막 틱의 입장까지 받은 뒤 여기서 포털을 닫는다.
		if (!member.bCompletionChainStarted &&
			(member.bCompleted || member.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING))
		{
			member.MarioEntryAnchor.reset();
		}

		member.bMarioSoloReturnRequired =
			std::count_if(m_Players.begin(), m_Players.end(), Is_AvailableMarioPlayer) == 1u;
		member.iMarioEntrantPlayerId = player->second.iPlayerId;
		member.iMarioEntrantSessionId = player->second.iSessionId;
		member.iMarioEntrantNetEntityId = player->second.iNetEntityId;

		if (!member.bCompletionChainStarted && !member.strCompletionChainSuccessPatternId.empty())
		{
			member.bCompleted = false;
			member.bCompletionChainAwaitingReturn = true;
		}

		Broadcast_KoukuBundleState(LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE);
		m_KoukuMario.Advance_After(member.iMarioEntryStage);
		std::cout << "[MarioEntry] player=" << entry.iPlayerId
				  << " stage=" << static_cast<unsigned>(member.iMarioEntryStage)
				  << " next=" << static_cast<unsigned>(m_KoukuMario.Get_NextEntryStage()) << '\n';
	}

	m_KoukuMario.Clear_Entries();

	if (!m_KoukuSaydonPatternTest.Members.empty() && std::all_of(
														 m_KoukuSaydonPatternTest.Members.begin(),
														 m_KoukuSaydonPatternTest.Members.end(),
														 Is_MarioEntryComplete))
	{
		Clear_KoukuSaydonPatternTest(true);
	}
}

// 호출 · CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp)
bool CGameRoom::Commit_KoukuMarioPhasePlayers(
	SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_MECHANIC_TRIGGER& trigger, const uint32_t serverTick)
{
	const auto* catalog = Resolve_KoukuProductCatalog();
	string status;
	const auto* pattern =
		catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, boss.strPatternId, status) : nullptr;

	// 판단 1. 이 단계의 애니메이션 전용 패턴을 확정하지 못하면 플레이어 상태 전환을 시작하지 않는다. 이동과 연출이 다른 단계에 걸리지 않게 한다.
	if (!pattern)
	{
		return false;
	}

	uint32_t durationMs = 0u;

	for (const auto& stage : pattern->Stages)
	{
		durationMs += stage.iDurationMs;
	}

	const auto deadline =
		CKoukuSaydonLogicRuntime::Add_Ticks(boss.iPatternStartTick, CKoukuSaydonLogicRuntime::Ticks_FromMs(durationMs));
	vector<pair<PLAYER_ID, SERVER_PLAYER>> staged;
	size_t living = 0u;

	for (const auto& [id, player] : m_Players)
	{
		if (player.Is_Human() && player.iCurrentHp && player.isCombatReady)
		{
			++living;
		}
	}

	for (const auto& [id, player] : m_Players)
	{
		if (!player.Is_Human() || !player.iCurrentHp || !player.isCombatReady || player.iMarioStage ||
			player.TriggerMove.isActive)
		{
			continue;
		}

		const float x = trigger.fTeleportX + static_cast<float>(staged.size()) * 1.25f;
		const float z = trigger.fTeleportZ;
		SERVER_NAV_POINT ground{};

		if (!m_ServerNavigation.Is_PointWalkableExact(x, z) || !m_ServerNavigation.Sample_Position(x, z, ground) ||
			!std::isfinite(ground.y) || std::abs(ground.y - trigger.fTeleportY) > 1.f ||
			!m_ServerCollisionSystem.Is_CirclePositionClear(x, ground.y + .8f, z, .35f, .8f, .35f, boss.iNetEntityId))
		{
			m_strStatus = "Mario formation preserved all players: authored destination is blocked";
			return false;
		}

		auto copy = player;

		Cancel_PlayerActionForPatternStatus(copy);
		// 이동을 멈춰도 피해 면역을 부여하지 않는다. 감금 해제 때
		// 되돌릴 상태를 저장하기 전에 진입 시의 준비 상태를 보존한다.
		copy.isCombatReady = player.isCombatReady;
		copy.fPositionX = x;
		copy.fPositionY = ground.y;
		copy.fPositionZ = z;
		copy.Clear_PatternBindStatus();
		staged.emplace_back(id, std::move(copy));
	}

	if (living >= 3u && !staged.empty())
	{
		const auto boundIndex = m_KoukuMario.Select_BoundIndex(staged.size());
		auto& bound = staged[boundIndex].second;
		// 무작위로 정한 정체와 관계없이 포로 위치는 실제 철창 기준점에 고정한다.
		std::swap(bound.fPositionX, staged.front().second.fPositionX);
		std::swap(bound.fPositionY, staged.front().second.fPositionY);
		std::swap(bound.fPositionZ, staged.front().second.fPositionZ);
		bound.bPatternBound = true;
		bound.iPatternBindOwnerNetEntityId = boss.iNetEntityId;
		bound.iPatternBindSequence = boss.iPatternSequence;
		bound.iPatternBindEndTick = deadline;
		bound.fPatternBindRestoreX = bound.fPositionX;
		bound.fPatternBindRestoreY = bound.fPositionY;
		bound.fPatternBindRestoreZ = bound.fPositionZ;
		bound.fPatternBindRestoreYawDegrees = bound.fYawDegrees;
		bound.bPatternBindRestoreCombatReady = bound.isCombatReady;
	}

	for (auto& [id, player] : staged)
	{
		m_Players.at(id) = std::move(player);
	}

	for (const auto& [id, player] : staged)
	{
		Guide_AnchorArrived(m_Players.at(id));
	}

	for (auto& [id, player] : m_Players)
	{
		if (player.Is_Human() && player.iMarioStage)
		{
			player.MarioReturnPosition = array<float, 3u>{trigger.fTeleportX, trigger.fTeleportY, trigger.fTeleportZ};
		}
	}

	m_strStatus = "Mario non-entrants placed at the authored Iron Maiden anchor";
	(void)serverTick;

	return true;
}

bool CGameRoom::HasNo_ConnectedLane(auto& entries, auto& lane)
{
	for (const auto& next : entries)
	{
		if (next.stage == lane.stage && string_view(next.arrival) == lane.exit)
		{
			return false;
		}
	}

	return true;
}

bool CGameRoom::Has_FinalMarioExit(auto& entries, const string& sourcePlacementId)
{
	for (const auto& lane : entries)
	{
		if (sourcePlacementId == lane.exit && HasNo_ConnectedLane(MARIO_LANES, lane))
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Is_MemberLaneExit(
	auto& entries, const string& sourcePlacementId, KOUKUSAYDON_PATTERN_TEST_MEMBER& member)
{
	for (const auto& lane : entries)
	{
		if (lane.stage == member.iMarioEntryStage && sourcePlacementId == lane.exit)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Is_MemberLaneArrival(
	auto& entries, const string& sourcePlacementId, KOUKUSAYDON_PATTERN_TEST_MEMBER& member)
{
	for (const auto& lane : entries)
	{
		if (lane.stage == member.iMarioEntryStage && sourcePlacementId == lane.arrival)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Complete_KoukuMarioReturn(
	SERVER_PLAYER& player, const string& sourcePlacementId, const uint32_t updateTick)
{
	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || player.TriggerMove.isActive || player.iMarioStage ||
		!player.iCurrentHp || player.eAction != PLAYER_ACTION_STATE::NONE)
	{
		return;
	}

	const bool terminalReturn = Has_FinalMarioExit(MARIO_LANES, sourcePlacementId);

	// 판단 1. 마리오의 최종 복귀에서만 공 도전 기록을 비운다. 중간 이동에서도 이를 비우면 남은 도전 판정이 사라진다.
	if (terminalReturn)
	{
		player.Clear_MarioBallChallenge();
	}

	for (auto& member : m_KoukuSaydonPatternTest.Members)
	{
		if (!member.bMarioSoloReturnRequired || member.bMarioReturnCompleted || member.bCompletionChainSuccessQueued ||
			member.iMarioEntrantPlayerId != player.iPlayerId || member.iMarioEntrantSessionId != player.iSessionId ||
			member.iMarioEntrantNetEntityId != player.iNetEntityId)
		{
			continue;
		}

		const bool terminal = Is_MemberLaneExit(MARIO_LANES, sourcePlacementId, member) &&
							  !Is_MemberLaneArrival(MARIO_LANES, sourcePlacementId, member);

		if (!terminal)
		{
			continue;
		}

		SERVER_NAV_POINT ground;

		if (!Resolve_MarioReturnDestination(player, ground) || !std::isfinite(player.fPositionX) ||
			!std::isfinite(player.fPositionY) || !std::isfinite(player.fPositionZ) ||
			std::abs(player.fPositionX - ground.x) > 0.05f || std::abs(player.fPositionZ - ground.z) > 0.05f ||
			std::abs(player.fPositionY - ground.y) > 0.25f)
		{
			m_strStatus = "Mario solo return did not reach its pinned return point";
			Clear_KoukuSaydonPatternTest(false, m_strStatus);
			return;
		}

		member.bMarioReturnCompleted = true;
		m_strStatus = "Mario solo entrant returned to Gate 3; phase 2 can begin";
		std::cout << "[MarioReturn] player=" << player.iPlayerId
				  << " stage=" << static_cast<unsigned>(member.iMarioEntryStage) << " completedTick=" << updateTick
				  << '\n';
	}
}

bool CGameRoom::Is_ChainEntryComplete(const KOUKUSAYDON_PATTERN_TEST_MEMBER& row)
{
	return row.bCompleted;
}

// 호출 · CGameRoom::Prepare_KoukuTestTick
void CGameRoom::Queue_KoukuCompletionChainSuccess(KOUKUSAYDON_PATTERN_TEST_MEMBER& member, const uint32_t serverTick)
{
	if (!member.bCompletionChainAwaitingReturn || member.bCompletionChainSuccessQueued)
	{
		return;
	}

	// 솔로 구역에서 복귀해도 저작된 Parent 전투는 계속될 수 있다.
	// 실제 종료 기록을 받은 뒤에만 이 액터를 2단계로 넘긴다.
	auto active = m_WorldEntities.begin();

	for (; active != m_WorldEntities.end(); ++active)
	{
		const auto& boss = *active;

		if (boss.iNetEntityId == member.iBossEntityId && !boss.strPatternId.empty())
		{
			break;
		}
	}

	if (active != m_WorldEntities.end())
	{
		return;
	}

	if (member.bParentSequenceStarted &&
		(member.iCompletionChainCompleted < member.iCompletionChainCount ||
		 !CKoukuSaydonLogicRuntime::Has_ReachedTick(serverTick, member.iNextStartTick)))
	{
		return;
	}

	// 판단 1. 일반 진입 Result의 마지막 tick 접촉은 room commit에서 성공 여부가 확정된다.
	// 아직 그 요청이 남아 있으면 종료나 후속 예약으로 판정을 앞서가지 않는다.
	if (!member.bCompletionChainStarted && !member.bMarioEntryConsumed &&
		m_KoukuMario.Has_EntryFor(member.strMemberId, member.iMarioEntryStartTick))
	{
		return;
	}

	if (!member.bMarioEntryConsumed && member.MarioEntryAnchor)
	{
		const auto* catalog = Resolve_KoukuProductCatalog();
		string status;
		const auto* root =
			catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, member.strMarioEntryPatternId, status)
					: nullptr;

		if (root)
		{
			for (const auto& window : root->LogicWindows)
			{
				if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && window.OnSuccess.size() == 1u &&
					window.OnSuccess.front().eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER &&
					!window.OnTimeout.empty())
				{
					for (auto& [id, player] : m_Players)
					{
						if (player.Is_Human() && player.iCurrentHp)
						{
							for (const auto& result : window.OnTimeout)
							{
								CKoukuSaydonLogicRuntime::Apply_Result(
									player,
									result,
									*member.MarioEntryAnchor,
									*catalog,
									nullptr,
									serverTick,
									m_TickDamageEvents);
							}
						}
					}

					// 저작 실패 결과를 한 번 적용한다. 체인 완료와 일반 입장 후속의 진행은 아래에서 구분한다.
					member.bMarioSoloReturnRequired = false;
					m_strStatus = "Mario phase 1 ended without an entrant; party defeated and phase 2 queued";
					break;
				}
			}
		}
	}

	member.MarioEntryAnchor.reset();

	if (!member.bCompletionChainStarted && !member.bMarioEntryConsumed)
	{
		// MARIO_ENTER의 후속은 실제 입장 성공에 속한다. 패턴 시간 종료는 성공이 아니다.
		// 실패한 단독 시연은 정상 종료하고, Play All의 원래 다음 항목과 대기 시각은 보존한다.
		member.bCompletionChainAwaitingReturn = false;
		member.strCompletionChainSuccessPatternId.clear();

		// 판단 2. 시험 멤버의 패턴이 더 남으면 다음 순번을 대기 상태로 바꿔 생애주기를 보낸다. 한 체인의 종료를 전체 시험 종료로 알리지 않는다.
		if (member.iPatternIndex + 1u < member.PatternIds.size())
		{
			++member.iPatternIndex;
			member.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
			Queue_KoukuSaydonPatternTestLifecycle(
				member.PatternIds[member.iPatternIndex],
				0u,
				0u,
				KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING,
				{},
				member.iBossEntityId);

			if (m_KoukuSaydonPatternTest.Members.size() == 1u)
			{
				m_KoukuSaydonPatternTest.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
			}
		}
		else
		{
			member.bCompleted = true;
			Stop_KoukuWorldOwner(member.strMemberId, true);

			// 판단 2-1. 남은 마리오 입장과 미완료 멤버가 모두 없어야 전체 시험을 닫을 수 있다. 보류한 참가자가 있는 동안 보스의 시험 상태를 비우지 않는다.
			if (m_KoukuMario.Get_PendingEntries().empty() && std::all_of(
																 m_KoukuSaydonPatternTest.Members.begin(),
																 m_KoukuSaydonPatternTest.Members.end(),
																 Is_ChainEntryComplete))
			{
				Clear_KoukuSaydonPatternTest(true);

				for (auto& boss : m_WorldEntities)
				{
					if (boss.iNetEntityId == member.iBossEntityId)
					{
						boss.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
						break;
					}
				}
			}
		}

		if (m_KoukuSaydonPatternTest.ePhase != KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
		{
			Broadcast_KoukuBundleState(KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE);
		}

		m_strStatus = "Mario entry did not commit; its success followup was not queued";
		return;
	}

	if (member.bMarioSoloReturnRequired && !member.bMarioReturnCompleted)
	{
		m_strStatus = "Mario phase 2 is waiting for the solo entrant to return to Gate 3";
		return;
	}

	const auto completedIndex = member.iPatternIndex;
	member.PatternIds.insert(
		member.PatternIds.begin() + completedIndex + 1u,
		member.strCompletionChainSuccessPatternId);
	member.TransitionTicks.insert(member.TransitionTicks.begin() + completedIndex, 1u);
	member.bCompletionChainSuccessQueued = true;
	member.bCompletionChainAwaitingReturn = false;
	member.bParentSequenceStarted = false;
	++member.iPatternIndex;
	member.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
	member.iNextStartTick = serverTick;
	Queue_KoukuSaydonPatternTestLifecycle(
		member.PatternIds[member.iPatternIndex],
		0u,
		0u,
		KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING,
		{},
		member.iBossEntityId);

	if (m_KoukuSaydonPatternTest.Members.size() == 1u)
	{
		m_KoukuSaydonPatternTest.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
	}

	m_strStatus = "Mario phase 2 admitted after the phase-1 entry verdict";
}

size_t CGameRoom::Remove_EndedSurfaces(vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, const uint32_t serverTick)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& support = *it;

		// 판단 1. 현재 서버 틱이 지지면 종료 틱에 도달한 것만 제외한다. 그전까지는 보스 패턴이 끝나도 플레이어의 바닥으로 남는다.
		if (Has_ReachedServerTick(serverTick, support.iEndTick))
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

bool CGameRoom::Matches_BossOnSurface(SERVER_WORLD_ENTITY& boss, const SERVER_NAVIGATION_SUPPORT_SURFACE& surface)
{
	const double dx = boss.fPositionX - surface.fCenterX, dz = boss.fPositionZ - surface.fCenterZ;

	return dx * dx + dz * dz <= static_cast<double>(surface.fRadiusM) * surface.fRadiusM;
}

bool CGameRoom::Contains_BossOnSurface(
	const vector<SERVER_NAVIGATION_SUPPORT_SURFACE>& entries, SERVER_WORLD_ENTITY& boss)
{
	for (const auto& surface : entries)
	{
		if (Matches_BossOnSurface(boss, surface))
		{
			return true;
		}
	}

	return false;
}

// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest, CGameRoom::Update_BossesAndSupport(GameRoom_FixedTick.cpp)
bool CGameRoom::Refresh_KoukuSupportSurfaces(const uint32_t serverTick)
{
	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA)
	{
		return true;
	}

	auto& schedule = m_KoukuSaydonPatternTest.SupportSchedule;

	Remove_EndedSurfaces(schedule, serverTick);
	vector<SERVER_NAVIGATION_SUPPORT_SURFACE> surfaces;

	for (const auto& support : schedule)
	{
		if (Has_ReachedServerTick(serverTick, support.iStartTick))
		{
			surfaces.push_back(support.Surface);
		}
	}

	const auto previousRevision = m_ServerNavigation.Get_Revision();
	const auto previousSurfaces = m_ServerNavigation.Get_RuntimeSupportSurfaces();
	vector<pair<NET_ENTITY_ID, float>> previousRootGrounds;

	// 판단 1. 발판 목록이 실제로 바뀔 때만 기존 보스의 지면 표본을 보관한다. 새 발판을 적용한 뒤 보스 위치가 얼마나 달라졌는지 같은 개체 기준으로 비교한다.
	if (surfaces != previousSurfaces)
	{
		for (const auto& boss : m_WorldEntities)
		{
			SERVER_NAV_POINT ground;

			if (CKoukuSaydonBrain::Is_ArenaBoss(m_eWorldId, boss) && !boss.PatternStageRootMotion.empty() &&
				m_ServerNavigation.Sample_Position(boss.fPositionX, boss.fPositionZ, ground))
			{
				previousRootGrounds.emplace_back(boss.iNetEntityId, ground.y);
			}
		}
	}

	string status;

	// 판단 2. 새 발판 목록을 내비게이션에 적용하지 못하면 시험을 종료하고 발판도 비워 본다. 일부 발판만 있는 상태에서 기믹을 계속 진행하지 않는다.
	if (!m_ServerNavigation.Set_RuntimeSupportSurfaces(surfaces, status))
	{
		Clear_KoukuSaydonPatternTest();
		string cleanupStatus;
		surfaces.clear();

		if (!m_ServerNavigation.Set_RuntimeSupportSurfaces(surfaces, cleanupStatus))
		{
			Mark_RuntimeFailure("kouku.support-surface-cleanup");
			return false;
		}

		m_strStatus = "KoukuSaydon support surface rejected: " + status;
	}

	const bool changed = previousRevision != m_ServerNavigation.Get_Revision();

	if (changed)
	{
		Invalidate_DynamicNavigationPaths();
	}

	if (!changed && surfaces.empty())
	{
		return true;
	}

	// 판단 3. 정지한 플레이어 아래에 바닥이 생겨도 이동 명령 없이 접지시킨다.
	// 부착·스크립트 이동·낙하 중 높이는 해당 동작이 계속 결정한다.
	for (auto& [id, player] : m_Players)
	{
		if (!player.iCurrentHp || player.eAction == PLAYER_ACTION_STATE::DEAD ||
			player.eAction == PLAYER_ACTION_STATE::FALLING || player.eAction == PLAYER_ACTION_STATE::GRABBED ||
			player.bPatternBound || player.bArenaEjectionActive || player.TriggerMove.isActive ||
			player.fKnockbackRemainingSeconds > 0.f)
		{
			continue;
		}

		SERVER_NAV_POINT ground;

		if (m_ServerNavigation.Is_PointWalkableExact(player.fPositionX, player.fPositionZ) &&
			m_ServerNavigation.Sample_Position(player.fPositionX, player.fPositionZ, ground))
		{
			player.fPositionY = ground.y;
		}
	}

	// 첫 원점을 기록하기 전부터 지면 위 높이는 원본 루트 모션이 결정한다. 발판
	// 교체에 따른 높이 차만 한 번 더하면 이후 샘플은 새 지면을 기준으로 계산된다.
	for (auto& boss : m_WorldEntities)
	{
		if (!CKoukuSaydonBrain::Is_ArenaBoss(m_eWorldId, boss) || !boss.iCurrentHp ||
			boss.eAction == SERVER_ENTITY_ACTION::DEAD || boss.fPatternForcedMotionSpeed != 0.f)
		{
			continue;
		}

		// 판단 4. 루트 이동 중인 보스는 이전 지면 표본과 같은 개체를 찾아야 높이 차를 보정할 수 있다. 발판 갱신 자체를 애니메이션의 수직 이동으로 더하지 않는다.
		if (!boss.PatternStageRootMotion.empty())
		{
			auto previous = previousRootGrounds.begin();

			for (; previous != previousRootGrounds.end(); ++previous)
			{
				const auto& sample = *previous;

				if (sample.first == boss.iNetEntityId)
				{
					break;
				}
			}

			SERVER_NAV_POINT ground;

			if (changed && previous != previousRootGrounds.end() &&
				m_ServerNavigation.Sample_Position(boss.fPositionX, boss.fPositionZ, ground))
			{
				boss.fPositionY += ground.y - previous->second;
			}

			continue;
		}

		if (!Contains_BossOnSurface(previousSurfaces, boss) && !Contains_BossOnSurface(surfaces, boss))
		{
			continue;
		}

		// 판단 5. 보스에 진행 중인 패턴이 있으면 제품 카탈로그에서 바로 그 움직임을 찾아 높이를 갱신한다. 대기 중인 보스의 복구 기준과 구분한다.
		if (!boss.strPatternId.empty())
		{
			const auto* catalog = Resolve_KoukuProductCatalog();
			string patternStatus;
			const auto* pattern =
				catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, boss.strPatternId, patternStatus)
						: nullptr;

			if (!pattern || pattern->BossMotion)
			{
				continue;
			}
		}

		SERVER_NAV_POINT ground;

		if (m_ServerNavigation.Is_PointWalkableExact(boss.fPositionX, boss.fPositionZ) &&
			m_ServerNavigation.Sample_Position(boss.fPositionX, boss.fPositionZ, ground))
		{
			boss.fPositionY = ground.y;
		}
	}

	return true;
}

// 호출 · CGameRoom::Broadcast_KoukuBundleState, CGameRoom::Build_PlayerEntryFrames(GameRoom_Admission.cpp)
bool CGameRoom::Build_KoukuBundleState(LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& message) const
{
	const auto& run = m_KoukuSaydonPatternTest;

	if (run.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE || run.Members.empty())
	{
		return false;
	}

	message = {};
	message.eWorldId = m_eWorldId;
	message.strEncounterId = run.Request.Scope.strEncounterId;
	message.strBundleId = run.Request.strBundleId;
	message.iRunEpoch = run.iRoomTestEpoch;
	message.iCommonStartTick = run.iCommonStartTick;
	message.iServerTick = m_iServerTick;
	message.PinnedGameplayRevision = run.PinnedGameplayRevision;
	message.iPinnedSourceRevision = run.iPinnedSourceRevision;
	message.DraftRowsRevision = run.Request.Scope.DraftRowsRevision;
	message.eState = run.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING
						 ? KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING
						 : KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE;

	for (const auto& member : run.Members)
	{
		KOUKUSAYDON_BUNDLE_MEMBER_STATE state;
		state.strMemberId = member.strMemberId;
		state.iBossNetEntityId = member.iBossEntityId;
		state.strPatternId = member.PatternIds[member.iPatternIndex];
		state.iPatternSequence = member.iPatternSequence;
		state.iStartTick = member.iNextStartTick;

		// 판단 1. 활성 멤버의 표시 상태는 룸 안에서 같은 보스를 찾아 그 실제 실행 상태를 반영한다. 예약 목록의 ID만으로 이미 재생된 것으로 표시하지 않는다.
		if (member.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE)
		{
			auto boss = m_WorldEntities.begin();

			for (; boss != m_WorldEntities.end(); ++boss)
			{
				const auto& entity = *boss;

				if (entity.iNetEntityId == member.iBossEntityId && entity.strPatternId == state.strPatternId &&
					entity.iPatternSequence == member.iPatternSequence)
				{
					break;
				}
			}

			if (boss != m_WorldEntities.end() && boss->iPatternStartTick)
			{
				state.iStartTick = boss->iPatternStartTick;
			}
		}

		state.eState = member.bCompleted ? KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED
										 : (member.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING
												? KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING
												: KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE);

		if (member.MarioEntryAnchor && !member.bMarioEntryConsumed && member.iMarioEntryStage >= 1u &&
			member.iMarioEntryStage <= 4u)
		{
			string status;
			const auto* catalog = Resolve_KoukuProductCatalog();
			const auto* root =
				catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, member.strMarioEntryPatternId, status)
						: nullptr;

			// 판단 2. 연쇄 패턴의 루트만 hold를 게시한다. Shared 직렬화기는 hold 없는 패턴 ID를
			// 거부하며, 일반 진입 패턴에 hold를 보내면 Client의 보스 표현이 멈춘다.
			if (root)
			{
				for (const auto& window : root->LogicWindows)
				{
					// 판단 2-1. 패턴 완료 횟수를 세는 창에서만 마리오 입장 패턴과 시작 틱을 묶음 상태에 싣는다. 다른 창의 일반 진행률과 구분한다.
					if (window.eKind == BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT)
					{
						state.strMarioEntryPatternId = member.strMarioEntryPatternId;
						state.iMarioEntryStartTick = member.iMarioEntryStartTick;
						state.iMarioEntryHoldMs = (std::max)(1u, window.iStartMs);
						state.iMarioEntryStage = member.iMarioEntryStage;
						state.fMarioEntryX = member.MarioEntryAnchor->fPositionX;
						state.fMarioEntryY = member.MarioEntryAnchor->fPositionY;
						state.fMarioEntryZ = member.MarioEntryAnchor->fPositionZ;
						state.fMarioEntryYawDegrees = member.MarioEntryAnchor->fYawDegrees;
						break;
					}
				}
			}
		}

		message.Members.push_back(std::move(state));
	}

	return true;
}

// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest, CGameRoom::Commit_KoukuMarioEntries
void CGameRoom::Broadcast_KoukuBundleState(const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE state)
{
	S2C_KOUKUSAYDON_BUNDLE_STATE message;

	if (!Build_KoukuBundleState(message))
	{
		return;
	}

	message.eState = state;
	CPacketWriter writer;

	// 판단 1. 구성된 번들 상태가 전송 형식에 맞아야 현재 실행 멤버들을 정확히 복제할 수 있다. 실패하면 방에 진단을 남기고 방송하지 않는다.
	if (!Write_Message(writer, message))
	{
		m_strStatus = "KoukuSaydon run state serialization failed";
		return;
	}

	for (const auto& [id, player] : m_Players)
	{
		if (const auto session = Find_Session(player.iSessionId);
			session && !session->Send_Frame(PACKET_TYPE::S2C_KOUKUSAYDON_BUNDLE_STATE, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

// 주요 호출 · CGameRoom::Stop_KoukuWorldOwner, CGameRoom::Update_KoukuWorldBodies
void CGameRoom::Broadcast_OwnedWorldSequence(const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& message)
{
	CPacketWriter writer;

	// 판단 1. 월드 시퀀스의 소유자와 재생 식별자가 메시지 규격에 들어가야 한다. 실패하면 다른 기본 시퀀스를 보내지 않고 구체적 오류를 남긴다.
	if (!Write_Message(writer, message))
	{
		m_strStatus = "KoukuSaydon owned World cue serialization failed";
		return;
	}

	for (const auto& [id, player] : m_Players)
	{
		if (const auto session = Find_Session(player.iSessionId);
			session && !session->Send_Frame(PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

size_t CGameRoom::Remove_MemberWorldPlays(
	vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY>& entries, const string& memberId)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& play = *it;

		// 판단 1. 특정 멤버의 중지는 그 멤버의 월드 재생만, 멤버 미지정 중지는 대상 목록 전체에 적용한다. 소유 범위를 같은 경로에서 구분한다.
		if (memberId.empty() || play.strMemberId == memberId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

size_t CGameRoom::Remove_MemberSupport(vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, const string& memberId)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& support = *it;

		// 판단 1. 멤버 하나를 정리할 때는 그 멤버의 지지면만 제외한다. 전체 실행 종료처럼 멤버를 비워 호출하면 모든 지지면을 정리한다.
		if (memberId.empty() || support.strMemberId == memberId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest, CGameRoom::Prepare_KoukuTestTick
void CGameRoom::Stop_KoukuWorldOwner(const string& memberId, const bool finished)
{
	if (!finished)
	{
		Cancel_KoukuWorldBodies(memberId);
	}

	if (!m_KoukuSaydonPatternTest.iRoomTestEpoch)
	{
		return;
	}

	S2C_WORLD_SEQUENCE_PLAY stop;
	stop.eOperation = finished ? WORLD_SEQUENCE_OPERATION::FINISH_OWNER : WORLD_SEQUENCE_OPERATION::STOP_OWNER;
	stop.iRunEpoch = m_KoukuSaydonPatternTest.iRoomTestEpoch;
	stop.strMemberId = memberId;
	stop.iServerTick = m_iServerTick;

	// 판단 1. 부모가 끝난 틱에 같은 실행·멤버의 2단계가 시작될 수 있다. 지연된
	// 큐가 다음 단계를 종료하지 않도록 중지 대상을 해당 패턴으로 한정한다.
	if (!memberId.empty())
	{
		for (const auto& member : m_KoukuSaydonPatternTest.Members)
		{
			if (member.strMemberId == memberId)
			{
				stop.iPatternSequence = member.iPatternSequence;
				break;
			}
		}
	}

	Broadcast_OwnedWorldSequence(stop);

	if (finished)
	{
		return;
	}

	Remove_MemberWorldPlays(m_KoukuSaydonPatternTest.WorldPlays, memberId);

	Remove_MemberSupport(m_KoukuSaydonPatternTest.SupportSchedule, memberId);

	for (auto it = m_KoukuSaydonPatternTest.Tails.begin(); it != m_KoukuSaydonPatternTest.Tails.end();)
	{
		if (!memberId.empty() && it->Member.strMemberId != memberId)
		{
			++it;
			continue;
		}

		Clear_KoukuPlayerTargets(*it->pOwner, it->Member.LogicLedger);
		CKoukuSaydonLogicRuntime::Discard(it->Member.LogicLedger, m_Players, it->pOwner.get());
		it = m_KoukuSaydonPatternTest.Tails.erase(it);
	}

	for (auto& member : m_KoukuSaydonPatternTest.Members)
	{
		if (memberId.empty() || member.strMemberId == memberId)
		{
			member.WorldCueByInstance.clear();
			member.WorldCueByOccurrence.clear();
		}
	}
}

bool CGameRoom::Has_WorldBodyCue(
	vector<KOUKU_DAMAGEABLE_WORLD_CUE>& entries, LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play)
{
	for (const auto& cue : entries)
	{
		if (cue.Play.iRunEpoch == play.iRunEpoch && cue.Play.strMemberId == play.strMemberId &&
			cue.Play.strCueId == play.strCueId)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Apply_KoukuLogicOutput(GameRoom_KoukuPlayerCommands.cpp)
bool CGameRoom::Stage_KoukuWorldBody(
	const BOSS_PATTERN_WORLD_COMBAT_BODY& body,
	LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play,
	const bool authoredMadness)
{
	if (!body.iMaximumHp || body.iMaximumHp > 1000000000u || !std::isfinite(body.fRadiusM) || body.fRadiusM <= .001f ||
		body.fRadiusM > 1000.f || (!play.bUntilDestroyed && (!authoredMadness || !play.iDurationMs)) ||
		!play.iRunEpoch || play.strMemberId.empty() || play.strCueId.empty() || play.strOccurrenceId.empty() ||
		m_iNextNetEntityId == INVALID_NET_ENTITY_ID || m_KoukuDamageableWorldCues.size() >= 1024u)
	{
		m_strStatus = "World combat body is invalid or its capacity is exhausted";
		return false;
	}

	// 판단 1. 월드 전투 몸체의 중심은 세 축 모두 허용 범위의 유한한 값이어야 한다. 한 축만 망가진 배치도 충돌 대상 목록에 싣지 않는다.
	for (const float coordinate : {body.fCenterX, body.fCenterY, body.fCenterZ})
	{
		if (!std::isfinite(coordinate) || std::abs(coordinate) > 100000.f)
		{
			m_strStatus = "World combat body center is invalid";
			return false;
		}
	}

	if (Has_WorldBodyCue(m_KoukuDamageableWorldCues, play))
	{
		m_strStatus = "World combat cue identity is already active";
		return false;
	}

	auto admittedPlay = play;
	admittedPlay.iCombatBodyNetEntityId = m_iNextNetEntityId;
	CPacketWriter validationWriter;

	if (!Write_Message(validationWriter, admittedPlay))
	{
		m_strStatus = "World combat cue cannot be serialized";
		return false;
	}

	SERVER_WORLD_ENTITY entity;
	entity.eKind = WORLD_BOOTSTRAP_KIND::WORLD_OBJECT;
	entity.iNetEntityId = m_iNextNetEntityId;
	entity.strPlacementId = play.strOccurrenceId;
	entity.iCurrentHp = entity.iMaximumHp = body.iMaximumHp;
	entity.fPositionX = body.fCenterX;
	entity.fPositionY = body.fCenterY;
	entity.fPositionZ = body.fCenterZ;
	entity.fCollisionRadius = body.fRadiusM;
	entity.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
	KOUKU_DAMAGEABLE_WORLD_CUE cue;
	cue.Play = admittedPlay;
	cue.iBodyId = entity.iNetEntityId;
	cue.iOwnerSessionId = m_KoukuSaydonPatternTest.iOwnerSessionId;

	if (play.strSequenceInstanceId == "world.object.instance.kouku.mario_circus_ball.aura")
	{
		cue.iMadnessSource = 1u;
	}
	else if (
		play.strSequenceInstanceId == "world.object.instance.kouku.odd_doll.large.att_battle_2_01" ||
		play.strSequenceInstanceId == "world.object.instance.kouku.odd_doll.att_battle_2_01")
	{
		cue.iMadnessSource = 2u;
	}

	if (authoredMadness)
	{
		cue.iMadnessSource = 0u;
	}

	// 판단 2. 광기를 일으키는 월드 몸체는 해당 관문의 제품 광기 정책에서 적용 수치를 찾아야 한다. 시각용 몸체만으로 광기 획득량을 결정하지 않는다.
	if (cue.iMadnessSource)
	{
		const auto* catalog = Resolve_KoukuProductCatalog();
		const auto* policy = catalog ? catalog->Find_KoukuMadnessPolicy(string(KOUKUSAYDON_G1_ENCOUNTER_ID)) : nullptr;

		if (!policy)
		{
			m_strStatus = "World madness source has no admitted policy";
			return false;
		}

		cue.MadnessPolicy = *policy;
		cue.iNextMadnessTick = Add_ServerTicksSkippingReservedZero(
			play.iStartTick,
			(policy->iSpecialIntervalMs * SERVER_TICK_HZ + 999u) / 1000u);
	}

	m_PendingKoukuWorldBodies.reserve(m_PendingKoukuWorldBodies.size() + 1u);
	m_KoukuDamageableWorldCues.reserve(m_KoukuDamageableWorldCues.size() + 1u);
	m_PendingKoukuWorldBodies.push_back(std::move(entity));
	m_KoukuDamageableWorldCues.push_back(std::move(cue));
	play = std::move(admittedPlay);
	++m_iNextNetEntityId;

	return true;
}

// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest, CGameRoom::Evaluate_KoukuSaydonPatternTest
void CGameRoom::Cancel_KoukuWorldBodies(const string& memberId, const SESSION_ID ownerSession)
{
	for (auto& cue : m_KoukuDamageableWorldCues)
	{
		// 판단 1. 멤버 ID와 소유 세션 조건이 맞는 큐만 취소로 표시한다. 다른 플레이어가 별도로 시작한 월드 몸체까지 제거하지 않는다.
		if ((memberId.empty() || cue.Play.strMemberId == memberId) &&
			(ownerSession == INVALID_SESSION_ID || cue.iOwnerSessionId == ownerSession))
		{
			cue.bCancelled = true;

			for (auto& body : m_WorldEntities)
			{
				if (body.iNetEntityId == cue.iBodyId)
				{
					body.iCurrentHp = 0u;
				}
			}

			for (auto& body : m_PendingKoukuWorldBodies)
			{
				if (body.iNetEntityId == cue.iBodyId)
				{
					body.iCurrentHp = 0u;
				}
			}
		}
	}
}

bool CGameRoom::Has_LiveCueOwner(vector<SERVER_WORLD_ENTITY>& entries, auto& cue)
{
	for (const auto& row : entries)
	{
		if (row.iNetEntityId == cue->Play.iBossNetEntityId && row.eKind == WORLD_BOOTSTRAP_KIND::BOSS &&
			row.iCurrentHp != 0u && row.eAction != SERVER_ENTITY_ACTION::DEAD)
		{
			return true;
		}
	}

	return false;
}

void CGameRoom::Retire_WorldContact(auto& cue, KOUKUSAYDON_PATTERN_TEST_MEMBER& member)
{
	if (member.strMemberId == cue->Play.strMemberId &&
		member.LogicLedger.iPatternSequence == cue->Play.iPatternSequence)
	{
		member.LogicLedger.RetiredWorldOccurrences.insert(cue->Play.strOccurrenceId);
	}
}

size_t CGameRoom::Remove_WorldObject(vector<SERVER_WORLD_ENTITY>& entries, const LostArk::Shared::NET_ENTITY_ID bodyId)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& row = *it;

		// 판단 1. 정리 대상이 월드 오브젝트이고 요청한 네트워크 번호도 같아야 목록에서 제외한다. 같은 방에 있는 전투 개체는 그대로 둔다.
		if (row.eKind == WORLD_BOOTSTRAP_KIND::WORLD_OBJECT && row.iNetEntityId == bodyId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

size_t CGameRoom::Remove_BodyEntity(vector<SERVER_WORLD_ENTITY>& entries, const LostArk::Shared::NET_ENTITY_ID bodyId)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& row = *it;

		// 판단 1. 제거할 몸체의 네트워크 번호를 비교해 나머지 개체의 순서를 유지한 채 압축한다. 목록 위치로 삭제하면 뒤의 생성·소멸로 대상이 달라질 수 있다.
		if (row.iNetEntityId == bodyId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

size_t CGameRoom::Remove_StoppedWorldPlay(
	vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY>& entries, LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& stop)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& row = *it;

		// 판단 1. 중지 요청은 실행 세대·멤버·큐가 가리키는 발생에 한정한다. 같은 리소스가 다른 실행에서 재생 중이어도 그 상태는 남긴다.
		if (row.iRunEpoch == stop.iRunEpoch && row.strMemberId == stop.strMemberId && row.strCueId == stop.strCueId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

// 주요 호출 · CGameRoom::Update_BossesAndSupport(GameRoom_FixedTick.cpp), CGameRoom::Update_SupportBeforePlayers(GameRoom_FixedTick.cpp)
void CGameRoom::Update_KoukuWorldBodies(const uint32_t serverTick)
{
	// 판단 1. 보스나 엔티티를 순회하는 도중 컨테이너를 바꾸지 않도록 방의 틱 경계에서만 호출한다.
	for (auto cue = m_KoukuDamageableWorldCues.begin(); cue != m_KoukuDamageableWorldCues.end();)
	{
		auto live = m_WorldEntities.begin();

		for (; live != m_WorldEntities.end(); ++live)
		{
			const auto& row = *live;

			if (row.iNetEntityId == cue->iBodyId)
			{
				break;
			}
		}

		auto pending = m_PendingKoukuWorldBodies.begin();

		for (; pending != m_PendingKoukuWorldBodies.end(); ++pending)
		{
			const auto& row = *pending;

			if (row.iNetEntityId == cue->iBodyId)
			{
				break;
			}
		}

		const bool alive = (live != m_WorldEntities.end() && live->iCurrentHp != 0u) ||
						   (pending != m_PendingKoukuWorldBodies.end() && pending->iCurrentHp != 0u);

		const bool ownerAlive = Has_LiveCueOwner(m_WorldEntities, cue);
		const bool expired = !cue->Play.bUntilDestroyed && cue->Play.iDurationMs &&
							 Has_ReachedServerTick(
								 serverTick,
								 Add_ServerTicksSkippingReservedZero(
									 cue->Play.iStartTick,
									 CKoukuSaydonLogicRuntime::Ticks_FromMs(cue->Play.iDurationMs)));

		if (!cue->bCancelled && alive && ownerAlive && !expired)
		{
			if (cue->iMadnessSource && Has_ReachedServerTick(serverTick, cue->iNextMadnessTick))
			{
				const auto& policy = cue->MadnessPolicy;
				const bool ball = cue->iMadnessSource == 1u;
				const auto& body = live != m_WorldEntities.end() ? *live : *pending;
				const float radius = ball ? policy.fBallRadiusM : policy.fDollRadiusM;
				const float yaw = cue->Play.fWorldRotationYDegrees * .017453292519943295f;
				const float forwardX = std::sin(yaw), forwardZ = std::cos(yaw);

				for (auto& [id, player] : m_Players)
				{
					if (!player.Is_Human() || !player.iCurrentHp || !player.isCombatReady || player.iMarioStage ||
						player.eAction == PLAYER_ACTION_STATE::FALLING || player.eAction == PLAYER_ACTION_STATE::DEAD ||
						player.eAction == PLAYER_ACTION_STATE::GRABBED || player.bPatternBound ||
						player.eMadnessForm != PLAYER_MADNESS_FORM::NORMAL ||
						std::abs(player.fPositionY - body.fPositionY) > 2.f)
					{
						continue;
					}

					const CombatCollision::BODY_CIRCLE_XZ target{
						player.fPositionX,
						player.fPositionZ,
						WorldCollision::PLAYER_HALF_EXTENT_X};

					// 공은 원본 반경 200cm 원형, 인형은 저장된 배치 좌표계의
					// 400cm·30도 브레스 부채꼴을 사용한다. 게이지 변화량은 프로젝트 조정값이다.
					const bool inside = ball ? CombatCollision::Circles_Overlap(
												   CombatCollision::CIRCLE_XZ{body.fPositionX, body.fPositionZ, radius},
												   target)
											 : (CombatCollision::Circle_IntersectsCone(
													target,
													body.fPositionX,
													body.fPositionZ,
													forwardX,
													forwardZ,
													radius,
													30.f) ||
												CombatCollision::Circle_IntersectsCone(
													target,
													body.fPositionX,
													body.fPositionZ,
													-forwardX,
													-forwardZ,
													radius,
													30.f));

					if (!inside)
					{
						continue;
					}

					const double gain = static_cast<double>(player.iMaximumMadness) *
										(ball ? policy.iBallGainPercent : policy.iDollGainPercent) / 100. *
										(ball ? policy.iBallMultiplierPercent : policy.iDollMultiplierPercent) / 100.;

					CServerCombatHitRuntime::Add_MadnessGauge(player, gain);

					if (player.iMaximumMadness && player.iCurrentMadness >= player.iMaximumMadness)
					{
						CKoukuSaydonLogicRuntime::Transform_ToClown(player, &policy, serverTick, 0u);
					}
				}

				cue->iNextMadnessTick = Add_ServerTicksSkippingReservedZero(
					serverTick,
					(policy.iSpecialIntervalMs * SERVER_TICK_HZ + 999u) / 1000u);
			}

			++cue;
			continue;
		}

		S2C_WORLD_SEQUENCE_PLAY stop;

		// 판단 1-1. 사라진 월드 큐의 실행 번호가 현재 시험과 맞을 때에만 멤버와 끝에 남은 창의 접촉 이력을 정리한다. 이전 실행의 종료가 새 객체를 지우지 않게 한다.
		if (m_KoukuSaydonPatternTest.iRoomTestEpoch == cue->Play.iRunEpoch)
		{
			for (auto& member : m_KoukuSaydonPatternTest.Members)
			{
				Retire_WorldContact(cue, member);
			}

			for (auto& tail : m_KoukuSaydonPatternTest.Tails)
			{
				Retire_WorldContact(cue, tail.Member);
			}
		}

		stop.eOperation = WORLD_SEQUENCE_OPERATION::STOP_CUE;
		stop.iRunEpoch = cue->Play.iRunEpoch;
		stop.strMemberId = cue->Play.strMemberId;
		stop.strCueId = cue->Play.strCueId;
		stop.strOccurrenceId = cue->Play.strOccurrenceId;
		stop.strSequenceInstanceId = cue->Play.strSequenceInstanceId;
		stop.iServerTick = serverTick;
		Broadcast_OwnedWorldSequence(stop);

		const auto bodyId = cue->iBodyId;

		Remove_WorldObject(m_WorldEntities, bodyId);

		Remove_BodyEntity(m_PendingKoukuWorldBodies, bodyId);

		Remove_StoppedWorldPlay(m_KoukuSaydonPatternTest.WorldPlays, stop);
		cue = m_KoukuDamageableWorldCues.erase(cue);
	}

	m_WorldEntities.reserve(m_WorldEntities.size() + m_PendingKoukuWorldBodies.size());

	for (auto& body : m_PendingKoukuWorldBodies)
	{
		m_WorldEntities.push_back(std::move(body));
	}

	m_PendingKoukuWorldBodies.clear();
}

// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest, CGameRoom::Evaluate_KoukuSaydonPatternTest
void CGameRoom::Queue_KoukuSaydonPatternTestLifecycle(
	const string& patternId,
	const uint32_t patternSequence,
	const uint32_t stageIndex,
	const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE state,
	string reason,
	const LostArk::Shared::NET_ENTITY_ID bossId)
{
	if (INVALID_SESSION_ID == m_KoukuSaydonPatternTest.iOwnerSessionId)
	{
		return;
	}

	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE message{};
	message.iRequestSequence = m_KoukuSaydonPatternTest.Request.iRequestSequence;
	message.eOperation = m_KoukuSaydonPatternTest.Request.eOperation;
	message.Scope = m_KoukuSaydonPatternTest.Request.Scope;
	message.iRoomTestEpoch = m_KoukuSaydonPatternTest.iRoomTestEpoch;

	const auto* member = Find_KoukuTestMember(bossId);
	message.iBossNetEntityId = member ? member->iBossEntityId : m_KoukuSaydonPatternTest.Members.front().iBossEntityId;
	message.strMemberId = member ? member->strMemberId : string{};
	message.strBundleId = m_KoukuSaydonPatternTest.Request.strBundleId;
	message.iCommonStartTick = m_KoukuSaydonPatternTest.iCommonStartTick;
	message.strPatternId = patternId;
	message.iPatternSequence = patternSequence;
	message.iStageIndex = stageIndex;
	message.eState = state;
	message.PinnedGameplayRevision = m_KoukuSaydonPatternTest.PinnedGameplayRevision;
	message.iPinnedSourceRevision = m_KoukuSaydonPatternTest.iPinnedSourceRevision;
	message.strReason = std::move(reason);
	m_PendingKoukuSaydonPatternTestLifecycle.push_back({m_KoukuSaydonPatternTest.iOwnerSessionId, message});

	const auto receipt = m_KoukuSaydonPatternTestReceiptBySessionId.find(m_KoukuSaydonPatternTest.iOwnerSessionId);

	if (m_KoukuSaydonPatternTestReceiptBySessionId.end() != receipt &&
		receipt->second.Request.iRequestSequence == message.iRequestSequence)
	{
		receipt->second.LastLifecycle = message;
	}
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
bool CGameRoom::Flush_KoukuSaydonPatternTestLifecycle()
{
	auto pending = std::move(m_PendingKoukuSaydonPatternTestLifecycle);

	m_PendingKoukuSaydonPatternTestLifecycle.clear();

	for (const TARGETED_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE& targeted : pending)
	{
		const shared_ptr<CClientSession> session = Find_Session(targeted.iSessionId);

		// 판단 1. 패턴 테스트 종료를 기다리던 세션이 이미 떠났으면 그 수신자만 건너뛴다. 남은 요청자의 수명주기 결과는 계속 보낸다.
		if (nullptr == session)
		{
			continue;
		}

		CPacketWriter writer;

		if (!Write_Message(writer, targeted.Message))
		{
			return false;
		}

		if (!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	return true;
}

size_t CGameRoom::Remove_MemberTriggers(
	vector<KOUKU_PENDING_MECHANIC_TRIGGER>& entries, KOUKUSAYDON_PATTERN_TEST_MEMBER& member)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& trigger = *it;

		// 판단 1. 종료하는 멤버의 보스 ID와 같은 기믹 트리거만 제거한다. 동시에 진행 중인 다른 멤버의 트리거는 예약 상태를 유지한다.
		if (trigger.iBossEntityId == member.iBossEntityId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

// 주요 호출 · CGameRoom::Commit_KoukuMarioEntries, CGameRoom::Complete_KoukuMarioReturn
void CGameRoom::Clear_KoukuSaydonPatternTest(const bool completed, string reason)
{
	m_KoukuMario.Clear_Entries();

	if (!completed)
	{
		Cancel_KoukuWorldBodies();
	}

	auto& run = m_KoukuSaydonPatternTest;

	// 판단 1. 독립 시연의 최종 종료는 유지용 해골까지 해제한다. Raid의 반복 Parent는
	// Raid epoch가 보드를 소유하므로 일반 패턴 완료 때 지우지 않는다.
	if (!m_KoukuRaid.Is_Running() && run.iRoomTestEpoch && m_KoukuBingo.iBoardEpoch == run.iRoomTestEpoch)
	{
		Stop_KoukuBingoDuration(true);
	}

	if (run.Members.empty())
	{
		run = {};
		return;
	}

	const auto& first = run.Members.front();

	Queue_KoukuSaydonPatternTestLifecycle(
		first.PatternIds[first.iPatternIndex],
		first.iPatternSequence,
		0u,
		completed ? KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED
				  : KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED,
		completed ? string{}
				  : (reason.empty() ? "KoukuSaydon run stopped or lost an admitted participant" : std::move(reason)));
	Broadcast_KoukuBundleState(
		completed ? KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED
				  : KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED);
	Stop_KoukuWorldOwner({}, completed);

	for (auto& member : run.Members)
	{
		SERVER_WORLD_ENTITY* boss = nullptr;

		for (auto& entity : m_WorldEntities)
		{
			if (entity.iNetEntityId == member.iBossEntityId)
			{
				boss = &entity;
				break;
			}
		}

		if (boss && !boss->strPatternId.empty())
		{
			m_KoukuSaydonBrain.Abort_Pattern(*boss, m_iServerTick);
		}

		if (!completed)
		{
			(void)
				Release_PlayerAttachments(member.iBossEntityId, 0.f, 0u, false, 0u, m_iServerTick ? m_iServerTick : 1u);
		}

		if (member.LogicLedger.Is_Active())
		{
			if (boss)
			{
				Clear_KoukuPlayerTargets(*boss, member.LogicLedger);
			}

			CKoukuSaydonLogicRuntime::Discard(member.LogicLedger, m_Players, boss);
		}

		// 판단 2. 명시적인 중지·재시작은 이번 실행이 예약한 일제 사격을 취소한다. 자연 종료 때는 남은 발사가 이어진다.
		if (!completed)
		{
			m_CombatObjectRuntime.Cancel_Source(member.iBossEntityId);
		}

		if (!completed)
		{
			Remove_MemberTriggers(m_PendingKoukuMechanicTriggers, member);
		}
	}

	if (completed)
	{
		run.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE;
	}
	else
	{
		run = {};
	}

	(void)Refresh_KoukuSupportSurfaces(m_iServerTick);
}

NS_END
