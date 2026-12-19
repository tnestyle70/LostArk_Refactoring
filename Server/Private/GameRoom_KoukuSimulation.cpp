// 관문과 테스트에서 승인한 패턴의 실제 자세·판정·후속 실행을 서버 고정 틱에서 진행한다.
#include "GameRoom.h"
#include "Shared_Macros.h"
#include "GameRoom_Internal.h"

#include <iostream>

NS_BEGIN(LostArk::Server)

// 관문 진행과 단독 패턴 테스트가 같은 실행 멤버·서버 시계를 사용한다. 실패한 실행은 방이 정리한다.
// 호출 · CGameRoom::Update_BossWorldEntity
bool CGameRoom::Update_KoukuSaydonBoss(SERVER_WORLD_ENTITY& Boss, const uint32_t iServerTick)
{
	auto* pMember = Find_KoukuTestMember(Boss.iNetEntityId);

	if (!pMember)
	{
		// 판단 1. 개별 패턴 소유자가 사라졌는데 보스가 여전히 패턴을 가리키면 진행을 중단한다. 종료된 테스트의 동작이 보스 틱에서 계속되지 않게 한다.
		if (!Boss.strPatternId.empty())
		{
			m_KoukuSaydonBrain.Abort_Pattern(Boss, iServerTick);
			m_strStatus = "KoukuSaydon boss had an unowned pattern occurrence";
			return false;
		}

		Boss.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
		return true;
	}

	if (pMember->bCompleted || pMember->bCompletionChainAwaitingReturn ||
		pMember->ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING)
	{
		return true;
	}

	const auto* pCatalog = Resolve_KoukuProductCatalog();
	string strStatus;
	const auto* pPattern = pCatalog && pMember->iPatternIndex < pMember->PatternIds.size()
							   ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(
									 *pCatalog,
									 pMember->PatternIds[pMember->iPatternIndex],
									 strStatus)
							   : nullptr;

	if (!pPattern || Boss.strPatternId != pPattern->strPatternId)
	{
		m_strStatus = "KoukuSaydon member lost its exact running pattern";
		Clear_KoukuSaydonPatternTest();
		return true;
	}

	if (!Update_KoukuPatternPose(Boss, *pPattern, *pCatalog, iServerTick, strStatus))
	{
		m_strStatus = strStatus;
		Clear_KoukuSaydonPatternTest();
		return true;
	}

	const auto strCompletedPatternId = Boss.strPatternId;
	const auto iSequence = Boss.iPatternSequence;
	const auto iStage = Boss.iPatternStageIndex;
	KOUKUSAYDON_LOGIC_OUTPUT Output;
	const auto* pBaseCatalog = m_GameplayCatalog.Resolve(m_KoukuSaydonPatternTest.PinnedGameplayRevision);

	if (!pBaseCatalog)
	{
		m_strStatus = "KoukuSaydon base gameplay pin is unavailable";
		Clear_KoukuSaydonPatternTest();
		return true;
	}

	CKoukuSaydonLogicRuntime::Update(
		Boss,
		*pPattern,
		pMember->LogicLedger,
		m_Players,
		*pBaseCatalog,
		pCatalog->Find_KoukuMadnessPolicy(Boss.strEncounterId),
		iServerTick,
		m_TickDamageEvents,
		Output,
		&m_ServerNavigation,
		&m_ServerCollisionSystem);
	Update_KoukuMarioEntry(*pMember, iServerTick);
	Update_KoukuPlayerTargets(Boss, *pPattern, pMember->LogicLedger, *pBaseCatalog, iServerTick);
	Output.bEndPatternEarly = Output.bEndPatternEarly || pMember->LogicLedger.bTrackingTargetReached;

	const auto SourceOwner = Boss;
	const bool bOutputCompleted = Apply_KoukuLogicOutput(Output, Boss, iServerTick);
	const bool bParentStarted = !bOutputCompleted && Start_KoukuParentSequence(*pMember, Boss, *pPattern, iServerTick);
	const bool bChainStarted =
		!bOutputCompleted && !bParentStarted && Start_KoukuCompletionChain(*pMember, Boss, *pPattern, iServerTick);
	const bool bEarly = bOutputCompleted || bChainStarted || bParentStarted;
	const auto eUpdate = bEarly ? KOUKUSAYDON_BRAIN_UPDATE_RESULT::PATTERN_COMPLETED
								: m_KoukuSaydonBrain.Update(Boss, *pCatalog, iServerTick, strStatus);

	// 판단 2. Brain이 단계 변경을 보고했을 때만 방이 소유하는 플레이어 단계 동작을 적용한다. 단순 포즈 갱신을 단계 이탈로 세지 않는다.
	if (eUpdate == KOUKUSAYDON_BRAIN_UPDATE_RESULT::STAGE_CHANGED)
	{
		if (!Commit_BossPatternPlayerStageActions(
				Boss,
				*pCatalog,
				strCompletedPatternId,
				pPattern->Stages[Boss.iPatternStageIndex].strActionId,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
				iServerTick,
				0u))
		{
			m_strStatus = "KoukuSaydon stage target selection failed";
			Clear_KoukuSaydonPatternTest();
			return true;
		}

		Queue_KoukuSaydonPatternTestLifecycle(
			strCompletedPatternId,
			Boss.iPatternSequence,
			Boss.iPatternStageIndex,
			LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE,
			{},
			Boss.iNetEntityId);
	}

	if (eUpdate == KOUKUSAYDON_BRAIN_UPDATE_RESULT::ABORTED_INVALID_DEFINITION ||
		eUpdate == KOUKUSAYDON_BRAIN_UPDATE_RESULT::ABORTED_BOSS_DEAD)
	{
		m_strStatus = strStatus;
		Clear_KoukuSaydonPatternTest();
		return true;
	}

	if (eUpdate != KOUKUSAYDON_BRAIN_UPDATE_RESULT::PATTERN_COMPLETED)
	{
		return true;
	}

	const bool bRetained =
		(!bEarly || bParentStarted) && Retain_KoukuPatternTail(*pMember, SourceOwner, *pPattern, iServerTick);

	if (!bRetained)
	{
		(void)Release_PlayerAttachments(Boss.iNetEntityId, 0.f, 0u, false, 0u, iServerTick);
		Clear_KoukuPlayerTargets(Boss, pMember->LogicLedger);
		CKoukuSaydonLogicRuntime::Discard(pMember->LogicLedger, m_Players, &Boss);
	}

	Queue_KoukuSaydonPatternTestLifecycle(
		strCompletedPatternId,
		iSequence,
		iStage,
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PATTERN_COMPLETED,
		{},
		Boss.iNetEntityId);
	Schedule_KoukuMemberAfterCompletion(*pMember, Boss, strCompletedPatternId, iSequence, iServerTick);

	return true;
}

// 현재 패턴의 이동을 확정한 뒤에만 같은 틱의 판정 창과 추적이 그 자세를 읽는다.
// 방향 연출을 수행하는 자식은 부모의 시작 tick과 stage를 보존한 채 복사한 자세를 계산한다.
bool CGameRoom::Update_KoukuPatternPose(
	SERVER_WORLD_ENTITY& Boss,
	const BOSS_PATTERN_DEFINITION& Pattern,
	const CGameplayCatalog& Catalog,
	const uint32_t iServerTick,
	string& strStatus)
{
	// 판단 1. 방향 전용 재생이 끝나는 틱에는 그 상태를 먼저 해제한다. 부모 패턴의 현재 자세와 별개로 남은 자식 방향이 다음 단계에 섞이지 않게 한다.
	if (Boss.KoukuDirectionPlayback &&
		CKoukuSaydonLogicRuntime::Has_ReachedTick(iServerTick, Boss.iKoukuDirectionEndTick))
	{
		Boss.KoukuDirectionPlayback.reset();
		Boss.iKoukuDirectionEndTick = 0u;
		Boss.bKoukuDirectionPlaybackComplete = false;
		Boss.bPatternStageRootOriginCaptured = false;
	}

	if (Boss.KoukuDirectionPlayback)
	{
		// 부모의 시계가 바뀌지 않도록 분리된 상태에서 단일 액터의 기존
		// 판단을 실행한다. 계산된 자세와 표현 조회값만 반영한다.
		auto pChild = std::make_shared<SERVER_WORLD_ENTITY>(*Boss.KoukuDirectionPlayback);
		const auto* pChildPattern =
			CKoukuSaydonBrain::Find_AnimationOnlyPattern(Catalog, pChild->strPatternId, strStatus);

		if (!pChildPattern || (!Boss.bKoukuDirectionPlaybackComplete && !CKoukuSaydonBrain::Apply_StageRootMotion(
																			*pChild,
																			*pChildPattern,
																			iServerTick,
																			m_ServerNavigation,
																			m_ServerCollisionSystem,
																			strStatus)))
		{
			strStatus = "Cross direction child failed: " + strStatus;
			return false;
		}

		// 판단 2. 방향 재생이 완료되지 않은 동안에는 자식 패턴의 접촉과 마지막 포즈를 함께 갱신한다. 끝난 분신의 마지막 표본을 새 공격으로 되풀이하지 않는다.
		if (!Boss.bKoukuDirectionPlaybackComplete)
		{
			Update_KoukuActorContacts(*pChild, *pChildPattern, Catalog, iServerTick);

			const auto FinalPose = *pChild;
			const auto eResult = m_KoukuSaydonBrain.Update(*pChild, Catalog, iServerTick, strStatus);

			if (eResult == KOUKUSAYDON_BRAIN_UPDATE_RESULT::PATTERN_COMPLETED)
			{
				*pChild = FinalPose;
				Boss.bKoukuDirectionPlaybackComplete = true;
			}
			else if (eResult == KOUKUSAYDON_BRAIN_UPDATE_RESULT::ABORTED_INVALID_DEFINITION ||
					 eResult == KOUKUSAYDON_BRAIN_UPDATE_RESULT::ABORTED_BOSS_DEAD)
			{
				strStatus = "Cross direction child failed: " + strStatus;
				return false;
			}
		}

		Boss.fPositionX = pChild->fPositionX;
		Boss.fPositionY = pChild->fPositionY;
		Boss.fPositionZ = pChild->fPositionZ;
		Boss.fYawDegrees = pChild->fYawDegrees;
		Boss.KoukuDirectionPlayback = std::move(pChild);
	}
	else
	{
		CKoukuSaydonBrain::Apply_BossMotion(Boss, Pattern, iServerTick);
		return CKoukuSaydonBrain::Apply_StageRootMotion(
			Boss,
			Pattern,
			iServerTick,
			m_ServerNavigation,
			m_ServerCollisionSystem,
			strStatus);
	}

	return true;
}

bool CGameRoom::Is_MechanicComplete(const KOUKUSAYDON_PATTERN_TEST_MEMBER& Value)
{
	return Value.bCompleted;
}

// 판정·잔여 타격·완료 통지가 끝난 뒤 마리오 대기, 부모 루프 또는 다음 행 중 하나를 결정한다.
// 마지막 멤버가 끝나면 방의 실행 상태를 해제하므로 이후 이 멤버를 다시 읽지 않는다.
void CGameRoom::Schedule_KoukuMemberAfterCompletion(
	KOUKUSAYDON_PATTERN_TEST_MEMBER& Member,
	SERVER_WORLD_ENTITY& Boss,
	const string& strCompletedPatternId,
	const uint32_t iSequence,
	const uint32_t iServerTick)
{
	const auto iCompletedIndex = Member.iPatternIndex;

	if (!Member.bCompletionChainStarted && Member.strMarioEntryPatternId == strCompletedPatternId &&
		!Member.strCompletionChainSuccessPatternId.empty())
	{
		// 판단 1. 마지막 tick의 입장 commit 뒤에 실패로 끝나도 원래 schedule의 대기 시간을 지킨다.
		if (iCompletedIndex + 1u < Member.PatternIds.size())
		{
			Member.iNextStartTick = GameRoomDetail::Add_ServerTicksSkippingReservedZero(
				iServerTick,
				(std::max)(1u, Member.TransitionTicks[iCompletedIndex]));
		}

		Member.bCompletionChainAwaitingReturn = true;
		Broadcast_KoukuBundleState(LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE);
		return;
	}

	if (Member.bCompletionChainStarted && Member.iCompletionChainCompleted < Member.iCompletionChainCount &&
		iCompletedIndex == Member.iCompletionChainFirstIndex + Member.iCompletionChainCompleted)
	{
		++Member.iCompletionChainCompleted;
		std::cout << "[MarioPatternChain] completed=" << Member.iCompletionChainCompleted << "/"
				  << Member.iCompletionChainCount << " pattern=" << strCompletedPatternId << " sequence=" << iSequence
				  << '\n';

		if (Member.iCompletionChainCompleted == Member.iCompletionChainCount)
		{
			// 이번 틱에 접수한 입장을 반영할 때까지 기준점을 유지한다.
			// Prepare는 기준점을 닫고 개인 구역 복귀 조건이 충족되면 성공을 예약한다.
			if (!Member.strCompletionChainSuccessPatternId.empty())
			{
				if (Member.bParentSequenceStarted)
				{
					Member.iNextStartTick = GameRoomDetail::Add_ServerTicksSkippingReservedZero(
						iServerTick,
						Member.TransitionTicks[iCompletedIndex]);
				}

				Member.bCompletionChainAwaitingReturn = true;
				Broadcast_KoukuBundleState(LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE);
				return;
			}

			// Success 단계가 없는 연쇄는 마지막 실제 완료 통지로
			// 끝낸다. 열린 포털과 마지막 틱의 대기 입장도 실행과 함께 정리한다.
			Member.MarioEntryAnchor.reset();
			m_KoukuMario.Cancel_EntriesFor(Member.strMemberId);
		}
	}

	// 연쇄가 없는 입장 패턴은 종료할 때 포털을 닫는다. 이번 갱신에서
	// 접촉한 플레이어의 입장이 대기 중이고 뒤 패턴이 실행을 이어가면, 확정
	// 단계가 소비할 때까지 입장 기준점과 요청을 보관한다. 마지막 틱에
	// 닿은 경우도 입장을 먼저 확정한 뒤 실행을 해제한다.
	if (Member.MarioEntryAnchor && !Member.bCompletionChainStarted &&
		Member.strMarioEntryPatternId == strCompletedPatternId && !m_KoukuMario.Has_EntryFor(Member.strMemberId))
	{
		Member.MarioEntryAnchor.reset();
		m_KoukuMario.Cancel_EntriesFor(Member.strMemberId);
	}

	if (Member.bParentSequenceStarted && Member.bParentSequenceLoops && iCompletedIndex == Member.iParentLastIndex)
	{
		Member.iPatternIndex = Member.iParentLoopIndex;
		Member.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
		Member.iNextStartTick =
			GameRoomDetail::Add_ServerTicksSkippingReservedZero(iServerTick, Member.TransitionTicks[iCompletedIndex]);
		Queue_KoukuSaydonPatternTestLifecycle(
			Member.PatternIds[Member.iPatternIndex],
			0u,
			0u,
			LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING,
			{},
			Boss.iNetEntityId);
		m_KoukuSaydonPatternTest.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
	}
	// 판단 2. 현재 멤버에 다음 패턴이 있으면 순번을 올리고 대기 상태와 다음 시작 틱을 기록한다. 완료와 다음 시작을 같은 순간의 중복 재생으로 처리하지 않는다.
	else if (iCompletedIndex + 1u < Member.PatternIds.size())
	{
		++Member.iPatternIndex;
		Member.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
		Member.iNextStartTick = GameRoomDetail::Add_ServerTicksSkippingReservedZero(
			iServerTick,
			(std::max)(1u, Member.TransitionTicks[iCompletedIndex]));
		Queue_KoukuSaydonPatternTestLifecycle(
			Member.PatternIds[Member.iPatternIndex],
			0u,
			0u,
			LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING,
			{},
			Boss.iNetEntityId);

		if (m_KoukuSaydonPatternTest.Members.size() == 1u)
		{
			m_KoukuSaydonPatternTest.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
		}
	}
	else
	{
		Member.bCompleted = true;
		Stop_KoukuWorldOwner(Member.strMemberId, true);

		if (m_KoukuMario.Get_PendingEntries().empty() && std::all_of(
															 m_KoukuSaydonPatternTest.Members.begin(),
															 m_KoukuSaydonPatternTest.Members.end(),
															 Is_MechanicComplete))
		{
			Clear_KoukuSaydonPatternTest(true);
			Boss.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
			return;
		}
	}

	Broadcast_KoukuBundleState(LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE);
}

NS_END
