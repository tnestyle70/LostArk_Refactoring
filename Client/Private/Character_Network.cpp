#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;
using namespace LostArk::Shared;

// 내비게이션이 지면 변화로 확인한 경우에만 수직 연속성 검사를 완화한다.
// 수평 위치가 끊기거나 다른 층으로 바뀌면 보간 상태를 초기화한다.
static bool Is_ContinuousGround(
	const CLocalMovePrediction::Vec3& from, const CLocalMovePrediction::Vec3& to, void* context)
{
	const auto* navigation = static_cast<const CNavigation*>(context);

	return nullptr != navigation && navigation->Is_GroundedSegmentContinuous(
										XMVectorSet(from.x, from.y, from.z, 1.f),
										XMVectorSet(to.x, to.y, to.z, 1.f));
}

// 대표 호출 위치 · CCharacter::Apply_LocalMoveSnapshot (반환값을 now에 저장)
// 경과 시간 계산에 사용할 단조 시계의 현재 값을 초 단위 실수로 반환한다.
static double LocalMoveClockSeconds()
{
	return chrono::duration<double>(chrono::steady_clock::now().time_since_epoch()).count();
}

bool_t CCharacter::Apply_NetworkState(const float3_t& position, f32_t yawDegrees, bool_t isMoving, uint32_t iServerTick)
{
	// 판단 1. client replication이 서버 상태를 character 표현 상태로 전달하는 public 함수이다.
	//character는 S2C_WORLD_SNAPSHOT을 직접 받지 않는다.
	//transform 존재 검사 -> position / yaw 유한성 검사 -> network target position 저장
	//network target yaw 저장 -> m_hasNetworkstate = true -> set locomotion(ismoving)
	if (nullptr == m_pTransformCom || !isfinite(position.x) || !isfinite(position.y) || !isfinite(position.z) ||
		!isfinite(yawDegrees))
	{
		return false;
	}

	//서버에서 받은 위치·방향·이동 상태를 표현에 반영한다.
	/* 첫 스냅샷의 yaw는 스폰 당시 방향이므로 즉시 적용한다.
	보간하면 생성 직후 제자리에서 몸을 돌리는 것처럼 보인다. */
	bool_t reset = !m_hasNetworkState;

	if (!reset && m_iNetworkSampleCount > 0)
	{
		const NETWORK_TRANSFORM_SAMPLE& newest = m_NetworkSamples[m_iNetworkSampleCount - 1];
		const f32_t dx = position.x - newest.vPosition.x;
		const f32_t dy = position.y - newest.vPosition.y;
		const f32_t dz = position.z - newest.vPosition.z;

		if (dx * dx + dy * dy + dz * dz > TELEPORT_DISTANCE_SQ)
		{
			reset = true;
		}
	}

	if (reset)
	{
		m_isNetworkMoveHandoffPending = false;
		m_fNetworkMoveHandoffRemaining = 0.f;
		m_iNetworkSampleCount = 0;
		m_fPresentationYawDegrees = yawDegrees;
		m_fPlaybackServerTick = static_cast<f32_t>(iServerTick) - INTERPOLATION_DELAY_TICKS;
		m_bAttachmentPresented = false;
		m_fAttachmentReleaseBlendSeconds = -1.f;
	}

	if (!m_hasNetworkState)
	{
		m_BoneChains.Reset();
	}

	if (m_iNetworkSampleCount > 0 && m_NetworkSamples[m_iNetworkSampleCount - 1].iServerTick >= iServerTick)
	{
		m_NetworkSamples[m_iNetworkSampleCount - 1].vPosition = position;
		m_NetworkSamples[m_iNetworkSampleCount - 1].fYawDegrees = yawDegrees;
	}
	else
	{
		if (NETWORK_SAMPLE_CAPACITY == m_iNetworkSampleCount)
		{
			for (size_t i = 1; i < NETWORK_SAMPLE_CAPACITY; ++i)
			{
				m_NetworkSamples[i - 1] = m_NetworkSamples[i];
			}

			--m_iNetworkSampleCount;
		}

		m_NetworkSamples[m_iNetworkSampleCount].iServerTick = iServerTick;
		m_NetworkSamples[m_iNetworkSampleCount].vPosition = position;
		m_NetworkSamples[m_iNetworkSampleCount].fYawDegrees = yawDegrees;
		++m_iNetworkSampleCount;
	}

	m_hasNetworkState = true;

	if (!m_isLocalMovePredictionEnabled)
	{
		Set_Locomotion(isMoving);
	}

	return true;
}

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
void CCharacter::Apply_LocalMoveSnapshot(const CLocalMovePrediction::Snapshot& snapshot, const bool_t isSkillAction)
{
	if (!m_isLocallyControlled || nullptr == m_pTransformCom)
	{
		return;
	}

	const double now = LocalMoveClockSeconds();
	const bool_t wasEnabled = m_isLocalMovePredictionEnabled;

	const auto visualBefore = Get_LocalMovePose();
	const auto* movementProfiler = CGameInstance::Get().Get_Profiler();

	const bool_t captureMovement = movementProfiler && movementProfiler->Is_Enabled();
	const auto disposition =
		m_LocalMovePrediction.ApplySnapshot(snapshot, now, visualBefore, Is_ContinuousGround, m_pNavigationCom.get());

	// 판단 1. disposition == CLocalMovePrediction::SnapshotDisposition::IGNORED에 따라 실행 대상이 갈린다. 이 조건이면
	// Get_LocalMovePose 호출로 진행하고 반대쪽은 m_isLocalMovePredictionEnabled 갱신을 수행한다.
	if (disposition == CLocalMovePrediction::SnapshotDisposition::IGNORED)
	{
		// 마하라카 진단용으로, 무시한 스냅샷의 위치가 현재 보이는 몸체와 크게 떨어졌을 때 기록한다.
		const auto visual = Get_LocalMovePose();
		const f32_t dx = visual.position.x - snapshot.position.x;
		const f32_t dz = visual.position.z - snapshot.position.z;

		if (LEVEL::MAHARAKA == static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID()) &&
			dx * dx + dz * dz > 1.5f * 1.5f)
		{
			Write_EffectFailureDiagnostic(
				"maharaka.localmove.ignored",
				"tick=" + to_string(snapshot.serverTick) + " moveSeq=" + to_string(snapshot.processedMoveSequence) +
					" canPredict=" + to_string(snapshot.canPredictMove ? 1 : 0) +
					" enabled=" + to_string(m_isLocalMovePredictionEnabled ? 1 : 0));
		}
	}
	else
	{
		m_isLocalMovePredictionEnabled = snapshot.canPredictMove;

		const bool_t preserveSkillHandoff =
			wasEnabled && !snapshot.canPredictMove && isSkillAction && m_hasNetworkState;

		if (m_isLocalMovePredictionEnabled || !isSkillAction)
		{
			m_isNetworkMoveHandoffPending = false;
			m_fNetworkMoveHandoffRemaining = 0.f;
		}

		if (preserveSkillHandoff)
		{
			m_isNetworkMoveHandoffPending = true;
		}

		if (disposition != CLocalMovePrediction::SnapshotDisposition::PRESERVE_LOCAL_PATH)
		{
			m_PathFollower.Cancel();
		}

		if (disposition == CLocalMovePrediction::SnapshotDisposition::RESET && !preserveSkillHandoff &&
			(snapshot.canPredictMove || wasEnabled || !m_hasNetworkState))
		{
			m_iNetworkSampleCount = 0u;
			m_fPlaybackServerTick = static_cast<f32_t>(snapshot.serverTick) - INTERPOLATION_DELAY_TICKS;
			Apply_LocalMovePose(
				{snapshot.position, snapshot.yawDegrees, snapshot.canPredictMove && snapshot.hasMoveGoal},
				0.f,
				true);
		}
	}

	if (captureMovement)
	{
		const auto visualAfter = Get_LocalMovePose();
		FProfilerMovementSample sample;
		sample.Kind = EProfilerMovementKind::Snapshot;
		sample.CharacterClass = static_cast<uint32_t>(m_eCharacterClass);
		sample.ServerTick = snapshot.serverTick;
		sample.Sequence = snapshot.processedMoveSequence;
		sample.Disposition = static_cast<uint32_t>(disposition);
		sample.Before = {visualBefore.position.x, visualBefore.position.y, visualBefore.position.z};
		sample.After = {visualAfter.position.x, visualAfter.position.y, visualAfter.position.z};
		sample.Authority = {snapshot.position.x, snapshot.position.y, snapshot.position.z};
		sample.Waypoint = {snapshot.nextWaypoint.x, snapshot.nextWaypoint.y, snapshot.nextWaypoint.z};

		if (disposition != CLocalMovePrediction::SnapshotDisposition::IGNORED)
		{
			sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::Accepted);
		}

		if (m_LocalMovePrediction.UsesLocalPath())
		{
			sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::PendingLocalPath);
		}

		if (m_isLocalMovePredictionEnabled)
		{
			sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::PredictionActive);
		}

		if (visualAfter.isMoving)
		{
			sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::Moving);
		}

		CProfilerCaptureIO::Record_MovementSample(movementProfiler, sample);
	}
}

// 직접 호출 · CPlayerController::Request_MoveToPointResolved(PlayerController.cpp)
bool_t CCharacter::Predict_NetworkMoveGoal(const uint32_t sequence, const float3_t& goal)
{
	const double now = LocalMoveClockSeconds();

	// 판단 1. goal.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_isLocallyControlled || nullptr == m_pTransformCom || !isfinite(goal.x) || !isfinite(goal.y) ||
		!isfinite(goal.z))
	{
		return false;
	}

	const auto* movementProfiler = CGameInstance::Get().Get_Profiler();

	optional<FProfilerMovementSample> movementSample;

	if (movementProfiler && movementProfiler->Is_Enabled())
	{
		movementSample.emplace();
		movementSample->Kind = EProfilerMovementKind::Command;
		movementSample->CharacterClass = static_cast<uint32_t>(m_eCharacterClass);
		movementSample->Sequence = sequence;
		movementSample->Waypoint = {goal.x, goal.y, goal.z};

		const auto before = Get_LocalMovePose();
		movementSample->Before = {before.position.x, before.position.y, before.position.z};
	}

	const bool_t localSubmitAccepted = Submit_LocalMove(sequence, goal, now);

	if (movementSample)
	{
		const auto after = Get_LocalMovePose();
		movementSample->After = {after.position.x, after.position.y, after.position.z};

		// 판단 2. 이 결과는 클라이언트가 이동 예측을 받아들였음을 뜻한다. 명령의 실제 승인은 서버 응답에서 확정한다.
		if (localSubmitAccepted)
		{
			movementSample->Flags |= static_cast<uint32_t>(EProfilerMovementFlags::Accepted);
		}

		if (m_LocalMovePrediction.UsesLocalPath())
		{
			movementSample->Flags |= static_cast<uint32_t>(EProfilerMovementFlags::PendingLocalPath);
		}

		if (m_isLocalMovePredictionEnabled)
		{
			movementSample->Flags |= static_cast<uint32_t>(EProfilerMovementFlags::PredictionActive);
		}

		if (after.isMoving)
		{
			movementSample->Flags |= static_cast<uint32_t>(EProfilerMovementFlags::Moving);
		}

		CProfilerCaptureIO::Record_MovementSample(movementProfiler, *movementSample);
	}

	return localSubmitAccepted;
}

// m_fNetworkMoveHandoffRemaining를 0.f로 되돌린다.
void CCharacter::Cancel_NetworkMovePrediction()
{
	if (!m_isLocallyControlled)
	{
		return;
	}

	m_LocalMovePrediction.Reset();
	m_isLocalMovePredictionEnabled = false;
	m_isNetworkMoveHandoffPending = false;
	m_fNetworkMoveHandoffRemaining = 0.f;
	m_PathFollower.Cancel();
}

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
// pSource 값을 m_pAttachmentSocketSource에 기록한다.
bool_t CCharacter::Apply_NetworkAttachment(
	const shared_ptr<const IPlayerHandGripSocketSource>& pSource, const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot)
{
	PLAYER_HAND_GRIP_LOCAL_OFFSET gripLocalOffset{};

	// 판단 1. m_pAttachmentSocketSource 갱신은 Try_Get_PlayerHandGripLocalOffset 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면
	// 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_hasNetworkState || nullptr == pSource || PLAYER_ATTACHMENT_SLOT::NONE == slot ||
		slot >= PLAYER_ATTACHMENT_SLOT::END || !pSource->Try_Get_PlayerHandGripLocalOffset(slot, gripLocalOffset) ||
		!CPlayerHandGripTransform::Is_ValidGripLocalOffset(gripLocalOffset))
	{
		Clear_NetworkAttachment();
		return false;
	}

	m_pAttachmentSocketSource = pSource;
	m_eAttachmentSlot = slot;
	m_AttachmentGripLocalOffset = gripLocalOffset;

	return true;
}

// m_pAttachmentSocketSource의 참조를 해제한다. m_AttachmentGripLocalOffset를 {}로 되돌린다.
void CCharacter::Clear_NetworkAttachment()
{
	m_pAttachmentSocketSource.reset();
	m_eAttachmentSlot = LostArk::Shared::PLAYER_ATTACHMENT_SLOT::NONE;
	m_AttachmentGripLocalOffset = {};
}

PATH_RESULT_CODE CCharacter::Request_Move(fvector_t vGoalPosition)
{
	// 판단 1. 유효하지 않은 Grid return 예외처리
	if (nullptr == m_pNavigationCom || nullptr == m_pTransformCom)
	{
		return PATH_RESULT_CODE::INVALID_GRID;
	}

	//PathFollower 객체에게 Path 요청
	const PATH_RESULT_CODE eResult =
		m_PathFollower.Request_Path(m_pNavigationCom, m_pTransformCom->Get_State(STATE::POSITION), vGoalPosition);

	// 판단 2. PATH_RESULT_CODE::SUCCESS 상태에 들어온 경우의 동작은 Set_Locomotion 호출로 처리한다.
	if (PATH_RESULT_CODE::SUCCESS == eResult)
	{
		Set_Locomotion(m_PathFollower.Has_Path());
	}

	return eResult;
}

// 직접 호출 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview(KoukuSaydonPresentationPlayer_LogicPreview.cpp)
bool_t CCharacter::Try_SampleTargetGround(const f32_t x, const f32_t z, float3_t& outPosition) const
{
	// 판단 1. x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pNavigationCom || !isfinite(x) || !isfinite(z))
	{
		return false;
	}

	// 겹쳐 있는 내비게이션 층 중 목표 지점이 속한 층을 몸체 높이로 구분한다.
	const f32_t hintY = nullptr != m_pTransformCom ? XMVectorGetY(m_pTransformCom->Get_State(STATE::POSITION)) : 0.f;

	return m_pNavigationCom->Try_SampleWalkablePoint(XMVectorSet(x, hintY, z, 1.f), outPosition);
}

// 경로 추종을 취소한 뒤 이동 표현을 정지 상태로 바꾼다.
void CCharacter::Cancel_Move()
{
	m_PathFollower.Cancel();
	Set_Locomotion(false);
}

bool_t CCharacter::Submit_LocalMove(const uint32_t sequence, const float3_t& goal, const double now)
{
	// 판단 1. m_pNavigationCom의 멤버 Get_MaxStepHeight에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_hasNetworkState || !m_isLocalMovePredictionEnabled || !m_LocalMovePrediction.Can_SubmitMove(now) ||
		nullptr == m_pNavigationCom)
	{
		return false;
	}

	const CLocalMovePrediction::Vec3 moveGoal{goal.x, goal.y, goal.z};

	// 판단 2. 같은 목표를 다시 지정하면 명령 순번만 갱신한다. 기존 경로와
	// 진행도, 최초의 응답·유효 시간 범위를 유지한다.
	if (m_LocalMovePrediction.IsSameMoveGoal(moveGoal))
	{
		return m_LocalMovePrediction.SubmitMove(sequence, now, Get_LocalMovePose(), &moveGoal);
	}

	// 새 클릭의 경로는 별도로 준비한다. 준비에 실패하면 앞서 진행 중인 이동 예측을 유지한다.
	CNavPathFollower stagedPath;

	if (PATH_RESULT_CODE::SUCCESS != stagedPath.Request_Path(
										 m_pNavigationCom,
										 m_pTransformCom->Get_State(STATE::POSITION),
										 XMLoadFloat3(&goal),
										 m_pNavigationCom->Get_MaxStepHeight()) ||
		!m_LocalMovePrediction.SubmitMove(sequence, now, Get_LocalMovePose(), &moveGoal))
	{
		return false;
	}

	m_PathFollower = move(stagedPath);
	Set_Locomotion(m_PathFollower.Has_Path());

	return true;
}

CLocalMovePrediction::Pose CCharacter::Get_LocalMovePose() const
{
	CLocalMovePrediction::Pose pose{};

	// 판단 1. m_pTransformCom의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pTransformCom)
	{
		return pose;
	}

	const vector_t position = m_pTransformCom->Get_State(STATE::POSITION);
	pose.position = {XMVectorGetX(position), XMVectorGetY(position), XMVectorGetZ(position)};
	pose.yawDegrees = m_fPresentationYawDegrees;
	pose.isMoving = m_isMoving;

	return pose;
}

// 호출 위치 · CCharacter::Apply_LocalMoveSnapshot
void CCharacter::Apply_LocalMovePose(
	const CLocalMovePrediction::Pose& pose, const f32_t fTimeDelta, const bool_t snapRotation)
{
	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(pose.position.x, pose.position.y, pose.position.z, 1.f));

	if (snapRotation)
	{
		m_fPresentationYawDegrees = pose.yawDegrees;
	}

	Update_PresentationYaw(pose.yawDegrees, fTimeDelta);
	// 로컬 예측이 도착하거나 거절되면 스냅샷 사이의 짧은 IDLE을 감출 필요가 없으므로 즉시 반영한다.
	m_fPendingIdleSeconds = -1.f;

	if (m_isMoving != pose.isMoving)
	{
		Commit_Locomotion(pose.isMoving);
	}
}

// 호출 위치 · CCharacter::Apply_LocalMovePose
void CCharacter::Update_PresentationYaw(const f32_t targetYawDegrees, const f32_t fTimeDelta)
{
	// 판단 1. 목표 yaw와 경과 시간이 유효한 경우에만 캐릭터 Transform의 표현 방향을 갱신한다.
	if (nullptr == m_pTransformCom || !isfinite(targetYawDegrees) || !isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	const f32_t difference = remainder(targetYawDegrees - m_fPresentationYawDegrees, 360.f);
	const f32_t step = (0u != m_iVehicleId ? VEHICLE_TURN_DEGREES_PER_SECOND : TURN_DEGREES_PER_SECOND) * fTimeDelta;

	m_fPresentationYawDegrees = remainder(m_fPresentationYawDegrees + (max)(-step, (min)(step, difference)), 360.f);
	m_pTransformCom->Rotation(0.f, m_fPresentationYawDegrees + m_fCreationPreviewYawOffsetDegrees, 0.f);
}

// 호출 위치 · CCharacter::Update_Transform
bool_t CCharacter::Update_LocalMovePrediction(const f32_t fTimeDelta)
{
	// 판단 1. m_pTransformCom의 멤버 Get_State에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_isLocalMovePredictionEnabled || !m_isLocallyControlled || nullptr == m_pTransformCom)
	{
		return false;
	}

	const double now = LocalMoveClockSeconds();
	auto frame = m_LocalMovePrediction.Update(now, fTimeDelta, Get_LocalMovePose());

	if (!frame.active)
	{
		return false;
	}

	if (frame.useLocalPath)
	{
		// 예측 계층이 값의 유효 기간과 외삽 한도를 정한다.
		// 이동 승인 전후에 같은 경과 시간을 사용한다.
		m_PathFollower.Update(
			m_pTransformCom,
			m_LocalMovePrediction.Get_MoveSpeed(),
			m_LocalMovePrediction.Get_LocalPathDeltaSeconds());

		auto predicted = Get_LocalMovePose();
		const vector_t look = m_pTransformCom->Get_State(STATE::LOOK);
		predicted.yawDegrees = XMConvertToDegrees(atan2f(XMVectorGetX(look), XMVectorGetZ(look)));
		predicted.isMoving = m_PathFollower.Has_Path();
		frame = m_LocalMovePrediction.CompleteLocalPathFrame(now, predicted);
	}

	if (frame.stopLocalPath)
	{
		m_PathFollower.Cancel();
	}

	float3_t ground{};

	if (nullptr != m_pNavigationCom &&
		m_pNavigationCom->Try_SampleWalkablePoint(
			XMVectorSet(frame.pose.position.x, frame.pose.position.y, frame.pose.position.z, 1.f),
			ground))
	{
		frame.pose.position.y = ground.y;
	}

	Apply_LocalMovePose(frame.pose, fTimeDelta);

	return true;
}

void CCharacter::Update_NetworkTransform(f32_t fTimeDelta)
{
	if (!m_hasNetworkState || nullptr == m_pTransformCom || 0 == m_iNetworkSampleCount)
	{
		return;
	}

	const f32_t oldestTick = static_cast<f32_t>(m_NetworkSamples[0].iServerTick);
	const f32_t newestTick = static_cast<f32_t>(m_NetworkSamples[m_iNetworkSampleCount - 1].iServerTick);

	m_fPlaybackServerTick += fTimeDelta * SERVER_TICK_HZ;

	const f32_t targetTick = newestTick - INTERPOLATION_DELAY_TICKS;
	const f32_t drift = targetTick - m_fPlaybackServerTick;

	if (fabsf(drift) > PLAYBACK_SNAP_TICKS)
	{
		m_fPlaybackServerTick = targetTick;
	}
	else
	{
		m_fPlaybackServerTick += drift * (min)(1.f, PLAYBACK_DRIFT_GAIN * fTimeDelta);
	}

	m_fPlaybackServerTick = (max)(oldestTick, (min)(newestTick, m_fPlaybackServerTick));

	size_t older = m_iNetworkSampleCount - 1;

	for (size_t i = 0; i + 1 < m_iNetworkSampleCount; ++i)
	{
		if (m_fPlaybackServerTick <= static_cast<f32_t>(m_NetworkSamples[i + 1].iServerTick))
		{
			older = i;
			break;
		}
	}

	const NETWORK_TRANSFORM_SAMPLE& from = m_NetworkSamples[older];
	const NETWORK_TRANSFORM_SAMPLE& to = m_NetworkSamples[(min)(older + 1, m_iNetworkSampleCount - 1)];

	vector_t next = XMVectorSet(to.vPosition.x, to.vPosition.y, to.vPosition.z, 1.f);
	f32_t targetYawDegrees = to.fYawDegrees;

	if (to.iServerTick > from.iServerTick)
	{
		const f32_t ratio = (m_fPlaybackServerTick - static_cast<f32_t>(from.iServerTick)) /
							static_cast<f32_t>(to.iServerTick - from.iServerTick);

		const vector_t fromPosition = XMVectorSet(from.vPosition.x, from.vPosition.y, from.vPosition.z, 1.f);
		next = XMVectorLerp(fromPosition, next, ratio);

		f32_t yawSpan = to.fYawDegrees - from.fYawDegrees;

		while (yawSpan > 180.f)
		{
			yawSpan -= 360.f;
		}

		while (yawSpan < -180.f)
		{
			yawSpan += 360.f;
		}

		targetYawDegrees = from.fYawDegrees + yawSpan * ratio;
	}

	// 판단 1. SPACE 또는 스킬 승인을 받으면 기존 스냅샷 보간기로
	// 넘긴다. 이미 화면에 표시한 로컬 예측 위치를 과거로 되돌리지 않는다.
	if (m_isNetworkMoveHandoffPending)
	{
		XMStoreFloat3(&m_NetworkMoveHandoffOffset, m_pTransformCom->Get_State(STATE::POSITION) - next);
		m_fNetworkMoveHandoffRemaining = NETWORK_MOVE_HANDOFF_SECONDS;
		m_isNetworkMoveHandoffPending = false;
	}

	if (m_fNetworkMoveHandoffRemaining > 0.f)
	{
		next +=
			XMLoadFloat3(&m_NetworkMoveHandoffOffset) * (m_fNetworkMoveHandoffRemaining / NETWORK_MOVE_HANDOFF_SECONDS);
		m_fNetworkMoveHandoffRemaining = (max)(0.f, m_fNetworkMoveHandoffRemaining - (max)(0.f, fTimeDelta));
	}

	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSetW(next, 1.f));

	Update_PresentationYaw(targetYawDegrees, fTimeDelta);
}

// 호출 위치 · CCharacter::Update_Transform
void CCharacter::Update_NetworkAttachmentTransform(const f32_t fTimeDelta)
{
	// 판단 1. m_pTransformCom의 멤버 Set_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pTransformCom)
	{
		return;
	}

	if (PLAYER_ACTION_STATE::GRABBED == m_eNetworkAction && PLAYER_ATTACHMENT_SLOT::NONE != m_eAttachmentSlot)
	{
		const shared_ptr<const IPlayerHandGripSocketSource> pSource = m_pAttachmentSocketSource.lock();
		PLAYER_HAND_GRIP_SOCKET_VIEW view{};
		float3_t position{};

		if (nullptr == pSource || !pSource->Try_Get_PlayerHandGripSocketView(m_eAttachmentSlot, view) ||
			!CPlayerHandGripTransform::Compose_WorldPosition(view, m_AttachmentGripLocalOffset, position))
		{
			/* 이번 프레임에 잡은 대상이 비활성·숨김 상태이거나 본을 찾을 수 없으면
			   Update_NetworkTransform이 방금 적용한 서버 위치를 유지한다. */
			return;
		}

		m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(position.x, position.y, position.z, 1.f));
		m_LastAttachedPosition = position;
		m_bAttachmentPresented = true;
		m_fAttachmentReleaseBlendSeconds = -1.f;
		return;
	}

	if (m_bAttachmentPresented)
	{
		m_bAttachmentPresented = false;
		m_fAttachmentReleaseBlendSeconds = 0.f;
	}

	if (m_fAttachmentReleaseBlendSeconds < 0.f)
	{
		return;
	}

	if (isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		m_fAttachmentReleaseBlendSeconds += fTimeDelta;
	}

	const f32_t ratio = (min)(1.f, m_fAttachmentReleaseBlendSeconds / ATTACHMENT_RELEASE_BLEND_SECONDS);
	const f32_t eased = ratio * ratio * (3.f - 2.f * ratio);
	const vector_t networkPosition = m_pTransformCom->Get_State(STATE::POSITION);
	const vector_t lastAttached =
		XMVectorSet(m_LastAttachedPosition.x, m_LastAttachedPosition.y, m_LastAttachedPosition.z, 1.f);

	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSetW(XMVectorLerp(lastAttached, networkPosition, eased), 1.f));

	if (ratio >= 1.f)
	{
		m_fAttachmentReleaseBlendSeconds = -1.f;
	}
}

NS_END
