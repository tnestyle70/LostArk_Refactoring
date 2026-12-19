// 쿠크 아레나의 월드 오브젝트와 마리오 기믹 표현을 준비·갱신하고 시퀀스 배치·검증·미리보기 입력을 연결한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "Level_KoukuSaydonArena.h"
#include "ValtanCinematicCameraController.h"
#include "KoukuArenaWorldObjects.h"
#include "Character.h"
#include "KoukuSaydon.h"
#include "CombatHUDViewModel.h"
#include "DeployPropObject.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "Effect_Presentation.h"
#include "SoundCueCatalog.h"
#include "RuntimeAssetRoot.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuArenaHiddenPlacements.h"
#include "Transform.h"
#include "WorldGameplayDocument.h"
#include "Gameplay/KoukuMarioBombContract.h"
#include "GameInstance.h"
#include "Profiler.h"

using namespace Client::KoukuArenaWorldObjects;

using namespace LostArk::Shared;

NS_BEGIN(Client::KoukuArenaWorldObjects)
#ifdef _DEBUG

// sample.yawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다. sample.shape가 "CYLINDER"인 분기에서는 segments에 32를 기록한다.
void Draw_WorldObjectColliderSamples(const vector<CWorldSequencePlayer::OBJECT_COLLIDER_SAMPLE>& samples)
{
	// 판단 1. 이 콜라이더 표시는 ImGui 프리뷰다. 그릴 대상과 화면 컨텍스트가 있어야 투영하고 카메라 뒤의 점은 화면
	// 좌표로 쓰지 않는다.
	if (!ImGui::GetCurrentContext())
	{
		return;
	}

	if (samples.empty())
	{
		return;
	}

	auto& game = Engine::CGameInstance::Get();

	const matrix_t view = XMLoadFloat4x4(game.Get_Transform(D3DTS::VIEW));
	const matrix_t projection = XMLoadFloat4x4(game.Get_Transform(D3DTS::PROJ));
	auto* viewport = ImGui::GetMainViewport();
	auto* draw = ImGui::GetBackgroundDrawList(viewport);
	const auto project = [&](fvector_t world, ImVec2& out)
	{
		const vector_t v = XMVector3TransformCoord(world, view);

		if (XMVectorGetZ(v) <= .1f)
		{
			return false;
		}

		const vector_t p = XMVector3TransformCoord(v, projection);
		out = {
			viewport->Pos.x + (XMVectorGetX(p) * .5f + .5f) * viewport->Size.x,
			viewport->Pos.y + (.5f - XMVectorGetY(p) * .5f) * viewport->Size.y};
		return std::isfinite(out.x) && std::isfinite(out.y);
	};

	for (const auto& sample : samples)
	{
		const ImU32 color = sample.behavior == "INSTANT_DEATH" ? IM_COL32(255, 65, 65, 240)
							: sample.hasGrip                   ? IM_COL32(70, 225, 255, 240)
															   : IM_COL32(255, 220, 65, 240);
		const auto line = [&](fvector_t a, fvector_t b)
		{
			ImVec2 pa{}, pb{};

			if (project(a, pa) && project(b, pb))
			{
				draw->AddLine(pa, pb, color, 1.5f);
			}
		};
		const vector_t center = XMLoadFloat3(&sample.center);

		if (sample.shape == "CYLINDER")
		{
			constexpr int segments = 32;
			const vector_t height = XMVectorSet(0.f, sample.halfExtents.y, 0.f, 0.f);

			for (int segment = 0; segment < segments; ++segment)
			{
				const float angle = XM_2PI * static_cast<float>(segment) / segments;
				const float nextAngle = XM_2PI * static_cast<float>(segment + 1) / segments;
				const vector_t a = center + XMVectorSet(
												std::cos(angle) * sample.halfExtents.x,
												0.f,
												std::sin(angle) * sample.halfExtents.x,
												0.f);
				const vector_t b = center + XMVectorSet(
												std::cos(nextAngle) * sample.halfExtents.x,
												0.f,
												std::sin(nextAngle) * sample.halfExtents.x,
												0.f);

				line(a - height, b - height);
				line(a + height, b + height);

				if (segment % (segments / 4) == 0)
				{
					line(a - height, a + height);
				}
			}
		}
		else
		{
			const matrix_t rotation = XMMatrixRotationY(XMConvertToRadians(sample.yawDegrees));
			vector_t corners[8];

			for (int corner = 0; corner < 8; ++corner)
			{
				corners[corner] = center + XMVector3TransformNormal(
											   XMVectorSet(
												   (corner & 1 ? 1.f : -1.f) * sample.halfExtents.x,
												   (corner & 2 ? 1.f : -1.f) * sample.halfExtents.y,
												   (corner & 4 ? 1.f : -1.f) * sample.halfExtents.z,
												   0.f),
											   rotation);
			}

			for (int corner = 0; corner < 8; ++corner)
			{
				for (int axis = 0; axis < 3; ++axis)
				{
					if (!(corner & (1 << axis)))
					{
						line(corners[corner], corners[corner | (1 << axis)]);
					}
				}
			}
		}

		if (sample.hasGrip)
		{
			const vector_t grip = XMLoadFloat3(&sample.gripPosition);

			for (int axis = 0; axis < 3; ++axis)
			{
				const vector_t radius =
					XMVectorSet(axis == 0 ? .12f : 0.f, axis == 1 ? .12f : 0.f, axis == 2 ? .12f : 0.f, 0.f);

				line(grip - radius, grip + radius);
			}

			line(center, grip);
		}
	}
}

#endif
NS_END

NS_BEGIN(Client)
bool_t CLevel_KoukuSaydonArena::Try_GetWorldSequencePlacementBaseline(
	const WORLD_SEQUENCE_INSTANCE& instance, float3_t& outPosition, const CWorldSequenceDocument* document) const
{
	if (instance.anchorKind != "WORLD" || instance.bindings.empty())
	{
		return false;
	}

	// 가져온 컷신 움직임은 인스턴스 위치가 0이고 키에 절대 맵
	// 좌표가 들어 있다. 첫 키를 실제 배치 중심으로 사용한다.
	const auto* sequence = document ? document->Find_Template(instance.templateId) : nullptr;
	const bool absoluteKeys = sequence && sequence->objectMotion.emissions.empty() && instance.position.x == 0.f &&
							  instance.position.y == 0.f && instance.position.z == 0.f;
	set<pair<WORLD_SEQUENCE_TARGET_KIND, string>> seen;
	double sumX = 0.0, sumY = 0.0, sumZ = 0.0;
	size_t count = 0u;

	// 판단 1. instance.bindings에서 id에 대응하는 항목을 찾기 위해 binding를 하나씩 대조한다.
	for (const auto& binding : instance.bindings)
	{
		// 판단 1-1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!seen.emplace(binding.targetKind, binding.targetId).second)
		{
			continue;
		}

		float3_t position{};

		if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			position = instance.position;

			const auto* track = absoluteKeys ? CWorldSequencePlayer::Find_Track(*sequence, binding.slotId) : nullptr;

			if (track && !track->keys.empty())
			{
				position = track->keys.front().positionOffset;
			}
		}
		else
		{
			uint64_t id = 0u;

			// 판단 1-2. m_DeployRuntime.Find도 id를 사용하므로 먼저 Try_ParseTargetId의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!CWorldSequencePlayer::Try_ParseTargetId(binding, id))
			{
				return false;
			}

			if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT)
			{
				const auto& placements = m_MapAssetManager.Get_Placements();
				const auto entry = std::find_if(
					placements.begin(),
					placements.end(),
					[id](const auto& value)
					{
						return value.record.placementId == id;
					});

				// 판단 1-3. placements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
				if (entry == placements.end())
				{
					return false;
				}

				position = entry->record.position;
			}
			else if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT)
			{
				const auto object = m_DeployRuntime.Find(id);
				float4_t rotation;

				if (!object || !object->Get_PlacedRootPose(position, rotation))
				{
					return false;
				}
			}
			else
			{
				return false;
			}
		}

		// 판단 1-4. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
		{
			return false;
		}

		sumX += position.x;
		sumY += position.y;
		sumZ += position.z;
		++count;
	}

	if (!count)
	{
		return false;
	}

	// 커튼 그룹 전체에 하나의 평행이동을 적용해 구성 요소 사이의 위치를 유지한다.
	outPosition = {float(sumX / count), float(sumY / count), float(sumZ / count)};

	return true;
}

// 입력 placements와 deploy를 CWorldSequencePlayer::Collect_ValidationTargets에 전달한다.
void CLevel_KoukuSaydonArena::Get_WorldObjectValidationTargets(
	WORLD_SEQUENCE_PLACEMENT_MAP& placements, WORLD_SEQUENCE_DEPLOY_MAP& deploy) const
{
	CWorldSequencePlayer::Collect_ValidationTargets(
		const_cast<CLevel_KoukuSaydonArena*>(this)->Make_WorldSequenceTargets(),
		placements,
		deploy);
}

bool_t CLevel_KoukuSaydonArena::Reload_WorldObjectRuntime(string& status)
{
	if (m_SequencePlayer.Has_ActiveInstances())
	{
		m_bWorldObjectReloadPending = true;
		status =
			"Saved World Objects are ready for the next play; the active Server sequence keeps its current revision.";
		return true;
	}

	m_bWorldObjectReloadPending = false;

	// 실행 중인 큐와 저작 미리보기는 각자 승인된 문서 사본을 소유한다.
	// 유휴 기준 문서를 교체해도 이미 진행 중인 자세를 멈추거나 바꾸지 않는다.
	const auto targets = Make_WorldSequenceTargets();

	if (!m_SequencePlayer.Load_Area("LV_LUT_MIDNIGHTC_ED", targets))
	{
		status = m_SequencePlayer.Get_Status();
		return false;
	}

	const auto loadedStatus = m_SequencePlayer.Get_Status();

	// 동일 revision Reload도 clone pool을 교체하므로 카드미로 준비 완료를 재사용하지 않는다.
	m_CardMazePreparation.reset();

	// 판단 1. 서버 실행 전 입장에서 이미 G1을 준비했을 수 있다. 명시적 WORLD
	// 재로드가 성공하면 소비되지 않은 그 준비만 정리하고 활성 장면의 사용권은 유지한다.
	if (m_pPendingGateObjects && m_pPendingGateObjects->serverRaidPrepared && !m_ServerRaidEnvironmentBaseline &&
		!m_pServerRaidCinematicBorrowedGateObjects)
	{
		Debug_CancelGateObjects();
		m_pPendingGateMapLights.reset();
		m_PendingGateMapLightSource.reset();
	}

	string preparationErrors;

	for (const auto& [instanceId, copies] :
		 {pair{"world.object.instance.kouku.card", 6u}, pair{"world.object.instance.kouku.joker_card", 1u}})
	{
		if (!m_SequencePlayer.Prewarm_ObjectInstances(instanceId, copies, targets))
		{
			if (!preparationErrors.empty())
			{
				preparationErrors += " / ";
			}

			preparationErrors += m_SequencePlayer.Get_Status();
		}
	}

	status = loadedStatus + (preparationErrors.empty() ? "; card clones prepared (6+1)."
													   : "; card prewarm incomplete: " + preparationErrors);

	if (!preparationErrors.empty())
	{
		OutputDebugStringA(("[WorldObjectReload][JokerPrewarm] " + status + "\n").c_str());
	}

	// 문서 적용은 이미 성공했다. 뒤이은 준비 경고로 로드 전체를 실패
	// 처리하거나 이전 revision의 자식 재생을 중지하지 않는다.
	return true;
}

void CLevel_KoukuSaydonArena::Debug_DrawBingoHammerColliders() const
{
#ifdef _DEBUG
	// Release에서는 빙고 판정과 Sequence를 유지하고 관측용 collider 수집·그리기만 생략한다.
	vector<CWorldSequencePlayer::OBJECT_COLLIDER_SAMPLE> samples;
	m_SequencePlayer.Collect_ObjectColliderSamples(samples);
	std::erase_if(
		samples,
		[](const auto& sample)
		{
			return !sample.instanceId.starts_with("world.sequence.instance.kouku.bingo.hammer.anchor.") ||
				   sample.colliderTrackId != "collider.bingo.hammer.head";
		});
	Draw_WorldObjectColliderSamples(samples);
#endif
}

bool_t CLevel_KoukuSaydonArena::Try_GetCinematicWorldBossAnchor(
	const string& archetype, const string& bone, CWorldSequencePlayer::PLAYER_ANCHOR& out, string& status) const
{
	status.clear();
	bool found = false;
	const auto collect = [&](const CWorldSequencePlayer& player)
	{
		CWorldSequencePlayer::PLAYER_ANCHOR candidate;
		string failure;

		if (!player.Try_GetPresentationBossAnchor(archetype, bone, candidate, failure))
		{
			if (!failure.empty())
			{
				status = std::move(failure);
			}

			return;
		}

		if (found && candidate.bodyModel != out.bodyModel)
		{
			status = "Multiple cinematic World actors own this Boss anchor: " + archetype;
			return;
		}

		out = candidate;
		found = true;
	};

	collect(m_SequencePlayer);

	// 판단 1. 여러 월드 시퀀스에서 같은 보스의 본을 찾을 수 있다. 서로 다른 몸체가 같은 앵커를 소유하면 임의로 하나를
	// 택하지 않고 충돌을 돌려준다.
	for (const auto& [id, cue] : m_OwnedWorldCues)
	{
		if (cue.player)
		{
			collect(*cue.player);
		}
	}

	for (const auto& [id, cue] : m_CompositionWorldPreviewCues)
	{
		if (cue.player)
		{
			collect(*cue.player);
		}
	}

	return found && status.empty();
}

CWorldSequencePlayer::TARGET_SET CLevel_KoukuSaydonArena::Make_WorldSequenceTargets()
{
	CWorldSequencePlayer::TARGET_SET targets;
	targets.levelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
	targets.pCatalog = &m_MapAssetManager.Get_Catalog();
	targets.pPlacements = &m_MapAssetManager.Get_MutablePlacements();
	targets.pDeployRuntime = &m_DeployRuntime;
	targets.device = m_pDevice;
	targets.context = m_pContext;
	targets.objectPreparationOwner = &m_SequencePlayer;

	if (m_ServerEncoreView)
	{
		// 부착 파티클에 값을 공급하는 객체는 레벨의 샘플 호출보다 오래 살 수 있다.
		// 불변 원본 시각과 카메라 값을 자체 보관해 레벨을 참조하지 않는다.
		const auto held = m_ServerEncoreView->heldPose;
		const auto authored = m_ServerEncoreView->authoredTrack;
		targets.objectWorldPostTransform =
			[held, authored](const string& instanceId, const f32_t sourceElapsedMs, float4x4_t& out, string& status)
		{
			XMStoreFloat4x4(&out, XMMatrixIdentity());

			if (instanceId != "world.sequence.instance.kouku.bingo.encore.saydon")
			{
				return true;
			}

			VALTAN_CINEMATIC_CAMERA_POSE source;

			if (!CValtanCinematicCameraController::Sample_Cue(authored, sourceElapsedMs / 1000.f, source) ||
				!CValtanCinematicCameraController::Build_ViewRebaseTransform(source, held, out))
			{
				status = "Encore actor could not preserve its captured player view.";
				return false;
			}

			return true;
		};
	}

	targets.playerAnchors = [this]()
	{
		vector<CWorldSequencePlayer::PLAYER_ANCHOR> anchors;
		vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
		vector<KOUKU_CARD_PRESENTATION_VIEW> players;

		m_Replication.Collect_KoukuPresentationViews(bosses, players);

		// 판단 1. anchors에 넣을 값은 players의 각 항목에서 가져온다.
		for (const auto& player : players)
		{
			const auto character = player.pCharacter.lock();

			if (!player.Snapshot.iCurrentHp || !character || !character->Get_Transform())
			{
				continue;
			}

			anchors.push_back({player.Snapshot.iNetEntityId, *character->Get_Transform()->Get_WorldMatrixPtr()});
		}

		return anchors;
	};
	targets.bossAnchor =
		[this](const string& archetype, const string& bone, CWorldSequencePlayer::PLAYER_ANCHOR& out, string& status)
	{
		if (Try_GetCinematicWorldBossAnchor(archetype, bone, out, status))
		{
			return true;
		}

		if (!status.empty())
		{
			return false;
		}

		vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
		vector<KOUKU_CARD_PRESENTATION_VIEW> players;

		m_Replication.Collect_KoukuPresentationViews(bosses, players);

		const KOUKU_BOSS_PRESENTATION_VIEW* selected = nullptr;

		for (const auto& boss : bosses)
		{
			// 판단 2. 이번 순회의 ID 기준은 archetype이다. boss.strArchetypeId 값이 다르면 이 항목을 건너뛴다.
			if (boss.strArchetypeId != archetype || boss.iOwnerBossNetEntityId || !boss.Snapshot.iCurrentHp)
			{
				continue;
			}

			if (selected)
			{
				status = "World Object Boss anchor is ambiguous: " + archetype;
				return false;
			}

			selected = &boss;
		}

		const auto actor = selected ? selected->pNpc.lock() : nullptr;

		// 판단 3. actor의 멤버 Get_Model에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!actor || !actor->Get_Transform())
		{
			status = "World Object Boss anchor is waiting for its living replicated actor: " + archetype;
			return false;
		}

		out.entityId = selected->Snapshot.iNetEntityId;
		return CWorldSequencePlayer::Resolve_BossBoneAnchor(
			actor->Get_Model(),
			*actor->Get_Transform()->Get_WorldMatrixPtr(),
			bone,
			out,
			status);
	};

	return targets;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_EncounterSequences(Level_KoukuSaydonArena.cpp)
void CLevel_KoukuSaydonArena::Update_MarioBallBouncePresentation(const f32_t timeDelta)
{
	Update_MarioLayoutPresentation();
	static const string instanceId = "world.sequence.instance.mario.striped_ball.bounce";
	const auto stage = CCombatHUDViewModel::Get().Get_Player().iMarioStage;

	if (stage < 1u || stage > 4u)
	{
		if (m_bMarioBallBounceRunning)
		{
			m_SequencePlayer.Stop_Instance(instanceId, Make_WorldSequenceTargets(), true);
		}

		m_bMarioBallBounceRunning = false;
		m_bMarioBallBounceFailed = false;
		m_iMarioBallBounceSnapshotTick = 0u;
		m_fMarioBallBounceSnapshotSeconds = 0.f;
		return;
	}

	if (m_bMarioBallBounceFailed || !std::isfinite(timeDelta) || timeDelta < 0.f)
	{
		return;
	}

	const auto* instance = m_SequencePlayer.Get_Document().Find_Instance(instanceId);
	const auto* sequence = instance ? m_SequencePlayer.Get_Document().Find_Template(instance->templateId) : nullptr;

	if (!instance || !sequence || !instance->enabled)
	{
		if (m_bMarioBallBounceRunning)
		{
			m_SequencePlayer.Stop_Instance(instanceId, Make_WorldSequenceTargets(), true);
		}

		m_bMarioBallBounceRunning = false;
		return;
	}

	const auto tick = m_Replication.Get_LastServerTick();

	if (tick != m_iMarioBallBounceSnapshotTick)
	{
		m_iMarioBallBounceSnapshotTick = tick;
		m_fMarioBallBounceSnapshotSeconds = 0.f;
	}
	else
	{
		m_fMarioBallBounceSnapshotSeconds = (std::min)(.1f, m_fMarioBallBounceSnapshotSeconds + timeDelta);
	}

	const double periodMs = static_cast<double>(sequence->durationMs) / instance->playbackSpeed;

	if (!std::isfinite(periodMs) || periodMs <= 0.)
	{
		return;
	}

	// 저작 배치에 상대적인 트랙을 같은 시각으로 샘플해 변위 누적을 막는다.
	// 판단 1. 트랙별 위상 키가 달라 이웃 오브젝트가 서로 다른 시점에 오르내린다.
	const double clockMs =
		static_cast<double>(tick) * (1000. / 30.) + static_cast<double>(m_fMarioBallBounceSnapshotSeconds) * 1000.;
	const f32_t elapsedMs = static_cast<f32_t>(instance->startDelayMs + std::fmod(clockMs, periodMs));
	const auto targets = Make_WorldSequenceTargets();

	if ((!m_SequencePlayer.Is_Playing(instanceId) && !m_SequencePlayer.Play(instanceId, targets)) ||
		!m_SequencePlayer.Seek_InstanceToMs(instanceId, elapsedMs, targets, false))
	{
		const auto failure = m_SequencePlayer.Get_Status();

		m_SequencePlayer.Stop_Instance(instanceId, targets, true);
		m_bMarioBallBounceRunning = false;
		m_bMarioBallBounceFailed = true;
		OutputDebugStringA(("[MarioBallBounce] " + failure + "\n").c_str());
		return;
	}

	m_bMarioBallBounceRunning = true;
}

void CLevel_KoukuSaydonArena::Update_MarioLayoutPresentation()
{
	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	string requestedInstanceId;

	// 판단 1. 살아 있는 플레이어의 서버 스냅샷이 지정한 마리오 배치만 재생한다. 빈 ID는 기존 배치의 종료 요청이다.
	if (player.iCurrentHp != 0u && player.iMarioStage >= 1u && player.iMarioStage <= 4u &&
		player.iMarioLayoutVariant >= 1u && player.iMarioLayoutVariant <= 3u)
	{
		requestedInstanceId = "world.sequence.instance.mario" + std::to_string(player.iMarioStage) + ".source.layout" +
							  std::to_string(player.iMarioLayoutVariant);
	}

	if (requestedInstanceId != m_strMarioLayoutInstance)
	{
		// 판단 2. 이전 배치가 소유한 표현을 먼저 정리한다. 배치가 바뀌면 새 ID에 대해 한 번 재생을 시도할 수 있다.
		if (!m_strMarioLayoutInstance.empty())
		{
			m_SequencePlayer.Stop_Instance(m_strMarioLayoutInstance, Make_WorldSequenceTargets(), true);
		}

		m_strMarioLayoutInstance = requestedInstanceId;
		m_bMarioLayoutFailed = false;
		m_bMarioLayoutStarted = false;
	}

	if (requestedInstanceId.empty() || m_bMarioLayoutFailed || m_bMarioLayoutStarted)
	{
		return;
	}

	const auto targets = Make_WorldSequenceTargets();

	if (m_SequencePlayer.Play(requestedInstanceId, targets))
	{
		m_bMarioLayoutStarted = true;
		return;
	}

	// 일부 표현만 만들어진 실패도 정리한다. 같은 스냅샷을 다시 받아도 이 배치를 매 프레임 생성하지 않는다.
	m_SequencePlayer.Stop_Instance(requestedInstanceId, targets, true);
	m_bMarioLayoutFailed = true;
	OutputDebugStringA(("[MarioLayout] " + requestedInstanceId + ": " + m_SequencePlayer.Get_Status() + "\n").c_str());
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_EncounterSequences(Level_KoukuSaydonArena.cpp)
void CLevel_KoukuSaydonArena::Update_MarioBallPresentation(const f32_t timeDelta)
{
	Update_MarioCombatPresentation();
	constexpr f32_t CURSE_NOTICE_SECONDS = 3.f;
	constexpr float BALL_CENTRE_HEIGHT_M = .47f;
	static constexpr const char* POP_EFFECTS[3] = {
		"effect.kouku.mario.ball.pop.red",
		"effect.kouku.mario.ball.pop.blue",
		"effect.kouku.mario.ball.pop.yellow"};
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	const auto& document = m_SequencePlayer.Get_Document();

	// 이번 프레임에 공의 탄성 이동을 갱신한 코드가 고른 배치를 따른다. 마리오 구간 밖에서는 비어 있다.
	const bool_t layoutChanged = m_strMarioLayoutInstance != m_strMarioBallLayoutInstance;

	if (layoutChanged)
	{
		/* 이전 배치 슬롯의 제어를 반환한다. 중지 시 저작 가시성이
           이미 복원됐으므로 여기서 강제로 표시하지 않는다. */
		if (const auto* previous = document.Find_Instance(m_strMarioBallLayoutInstance))
		{
			for (const auto& binding : previous->bindings)
			{
				if (uint64_t placementId = 0u; CWorldSequencePlayer::Try_ParseTargetId(binding, placementId))
				{
					m_SequencePlayer.Set_PlacementSuppressed(placementId, false);
				}
			}
		}

		m_strMarioBallLayoutInstance = m_strMarioLayoutInstance;
		m_iMarioPoppedBallsSeen = 0u;
		m_iMarioCurseSeen = 0u;
		m_iMarioCurseNoticeQueue = 0u;
		m_iMarioCurseNoticeColor = -1;
		m_fMarioCurseNoticeSeconds = 0.f;
	}

	const auto* layout =
		m_strMarioBallLayoutInstance.empty() ? nullptr : document.Find_Instance(m_strMarioBallLayoutInstance);
	const uint16_t popped = layout ? player.iMarioPoppedBallMask : uint16_t{};
	const uint8_t curse = layout ? player.iMarioCurseReleasedMask : uint8_t{};
	const bool hasObjective = layout && player.isValid && player.iMarioStage >= 1u && player.iMarioStage <= 4u &&
							  player.iMarioRequiredColor >= 1u && player.iMarioRequiredColor <= 3u;
	const uint8_t progressColor = hasObjective ? player.iMarioRequiredColor : uint8_t{};
	const uint8_t progressCount = hasObjective ? player.iMarioMatchingBallCount : uint8_t{};

	// 판단 1. 반복 스냅샷이나 목표와 다른 색의 공 파괴는 안내를 다시 시작하지 않는다.
	// 입장·새 목표·복귀 시에는 소리 없이 비교 기준만 잡는다.
	if (layoutChanged || progressColor != m_iMarioProgressColor || progressCount < m_iMarioProgressCount)
	{
		m_fMarioProgressNoticeSeconds = 0.f;
	}
	else if (progressCount > m_iMarioProgressCount)
	{
		m_fMarioProgressNoticeSeconds = MARIO_PROGRESS_HOLD_SECONDS + MARIO_PROGRESS_FADE_SECONDS;
	}
	else
	{
		m_fMarioProgressNoticeSeconds =
			(std::max)(0.f,
					   m_fMarioProgressNoticeSeconds - (std::isfinite(timeDelta) && timeDelta > 0.f ? timeDelta : 0.f));
	}

	m_iMarioProgressColor = progressColor;
	m_iMarioProgressCount = progressCount;

	/* 진입 전에 이미 터진 공은 연기나 안내 없이 숨긴다. 연기와 안내는
       실제 파괴가 발생한 시점의 연출이다. */
	const uint16_t changed = static_cast<uint16_t>(popped ^ m_iMarioPoppedBallsSeen);
	auto& placements = m_MapAssetManager.Get_MutablePlacements();

	for (size_t slot = 0u; layout && slot < layout->bindings.size() && slot < 16u; ++slot)
	{
		const uint16_t bit = static_cast<uint16_t>(1u << slot);
		uint64_t placementId = 0u;

		// 판단 2. m_SequencePlayer.Set_PlacementSuppressed도 placementId를 사용하므로 먼저 Try_ParseTargetId의 결과를
		// 확인한다. 이 항목은 건너뛴다.
		if (!(changed & bit) || !CWorldSequencePlayer::Try_ParseTargetId(layout->bindings[slot], placementId))
		{
			continue;
		}

		const bool_t hidden = 0u != (popped & bit);

		m_SequencePlayer.Set_PlacementSuppressed(placementId, hidden);
		auto* entry = CWorldSequencePlayer::Find_Placement(placements, placementId);

		// 판단 3. entry의 멤버 record에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == entry)
		{
			continue;
		}

		(void)CMapAssetManager::Set_RuntimeVisible(*entry, !hidden);

		if (!hidden || layoutChanged)
		{
			continue;
		}

		const string& asset = entry->record.assetId;
		const int color = asset == "MAP_MARIO_RED_STAR_BALL" ? 0
						  : asset == "MAP_MARIO_BLUE_BALL"   ? 1
						  : asset == "MAP_MARIO_YELLOW_BALL" ? 2
															 : -1;

		if (color < 0)
		{
			continue;
		}

		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC spawn;
		spawn.iLevelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
		spawn.strPlacementId =
			"mario.ball.pop:" + std::to_string(placementId) + ":" + std::to_string(player.iServerTick);
		spawn.strEffectAssetId = POP_EFFECTS[color];
		spawn.iSpawnTick = player.iServerTick;
		XMStoreFloat4x4(
			&spawn.RootWorld,
			XMMatrixTranslation(
				entry->record.position.x,
				entry->record.position.y + BALL_CENTRE_HEIGHT_M,
				entry->record.position.z));
		EFFECT_WORLD_ROOT_HANDLE handle;
		string status;

		if (!CEffectPresentationService::Spawn_LevelPlacement(spawn, handle, status))
		{
			OutputDebugStringA(("[MarioBall] " + status + "\n").c_str());
		}

		const auto& variants = CSoundCueCatalog::Find_Variants("Mario", "CircusBall1_Attack5_Shot2");

		if (!variants.empty())
		{
			CGameInstance::Get().Play_Sound(
				CRuntimeAssetRoot::Resolve(variants[static_cast<size_t>(std::rand()) % variants.size()]).wstring(),
				1.f);
		}
	}

	m_iMarioPoppedBallsSeen = popped;

	if (!layoutChanged)
	{
		m_iMarioCurseNoticeQueue |= static_cast<uint8_t>(curse & ~m_iMarioCurseSeen);
	}

	m_iMarioCurseSeen = curse;

	if (m_iMarioCurseNoticeColor >= 0)
	{
		m_fMarioCurseNoticeSeconds -= std::isfinite(timeDelta) && timeDelta > 0.f ? timeDelta : 0.f;

		if (m_fMarioCurseNoticeSeconds <= 0.f)
		{
			m_iMarioCurseNoticeColor = -1;
		}
	}

	for (int color = 0; m_iMarioCurseNoticeColor < 0 && color < 3; ++color)
	{
		if (m_iMarioCurseNoticeQueue & (1u << color))
		{
			m_iMarioCurseNoticeQueue &= static_cast<uint8_t>(~(1u << color));
			m_iMarioCurseNoticeColor = color;
			m_fMarioCurseNoticeSeconds = CURSE_NOTICE_SECONDS;
		}
	}
}

void CLevel_KoukuSaydonArena::Update_MarioCombatPresentation()
{
	const auto& hud = CCombatHUDViewModel::Get();

	const auto& local = hud.Get_Player();
	const bool currentMario = local.isValid && local.iMarioStage != 0u;
	const bool inMario = currentMario || m_bMarioCombatWasActive;

	m_bMarioCombatWasActive = currentMario;

	const auto character = m_Replication.Get_LocalCharacter();
	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;

	if (inMario && character)
	{
		m_Replication.Collect_KoukuPresentationViews(bosses, players);
	}

	const auto view = std::find_if(
		players.begin(),
		players.end(),
		[&](const auto& row)
		{
			return row.pCharacter.lock() == character;
		});
	const auto playSound = [](const char* event)
	{
		const auto& variants = CSoundCueCatalog::Find_Variants("Mario", event);

		if (!variants.empty())
		{
			CGameInstance::Get().Play_Sound(
				CRuntimeAssetRoot::Resolve(variants[static_cast<size_t>(std::rand()) % variants.size()]).wstring(),
				1.f);
		}
	};

	const bool knockedDown = currentMario && local.eAction == PLAYER_ACTION_STATE::KNOCKDOWN;

	if (currentMario && local.iCurrentHp && m_bMarioWasKnockedDown && !knockedDown)
	{
		playSound("JumpClown1_StandUp1");
	}

	m_bMarioWasKnockedDown = knockedDown;
	uint32_t newest = m_iMarioDamageTick;
	bool sounded = false;

	for (const auto& retained : hud.Get_DamageEvents())
	{
		newest = (std::max)(newest, retained.iServerTick);

		const auto& event = retained.Event;

		// 판단 1. 이번 순회가 찾는 엔티티 ID는 view다. event.iTargetNetEntityId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (retained.iServerTick <= m_iMarioDamageTick || !inMario || view == players.end() ||
			event.iTargetNetEntityId != view->Snapshot.iNetEntityId || event.isOutgoing || !event.iAmount ||
			event.eHitFlag == DAMAGE_HIT_FLAG::HEAL)
		{
			continue;
		}

		if (!sounded)
		{
			playSound(
				!local.iCurrentHp                                 ? "JumpClown1_Death1"
				: local.eAction == PLAYER_ACTION_STATE::KNOCKDOWN ? "JumpClown1_Down1"
																  : "JumpClown1_Damage1");
			sounded = true;
		}
		// 비행 공의 충돌 이펙트는 세대가 명시된 신뢰성 있는 STOP을 따른다.
		// 보호막·체력 피해가 나뉘는 일시적인 피해 이력으로 판단하지 않는다.
	}

	// 마리오 밖에서도 보관된 전투 이력을 소비해 다음 진입 때 지난 사건이 재생되지 않게 한다.
	m_iMarioDamageTick = newest;
}

bool_t CLevel_KoukuSaydonArena::Ready_MarioBombPresentation(string& status)
{
	const auto& bindings = MarioBomb::BINDINGS;
	CWorldGameplayDocument world;
	const auto path =
		CMapAssetCatalog::Get_MapDataRoot().parent_path() / "World" / "LV_LUT_MIDNIGHTC_ED.viewer.world.json";

	if (!world.Load(path, "LV_LUT_MIDNIGHTC_ED", status))
	{
		return false;
	}

	const auto& source = m_SequencePlayer.Get_Document();
	const auto* base = source.Find_Instance("world.object.instance.mario.clown_face_ball.show");
	const auto* motion = base ? source.Find_Template(base->templateId) : nullptr;

	// 판단 1. base의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!base || !motion || base->bindings.size() != 1u ||
		base->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
		motion->tracks.size() != 1u || motion->tracks.front().keys.empty() || !motion->animationTracks.empty() ||
		!motion->effectTracks.empty())
	{
		status = "Mario clown face ball show motion is missing or incompatible.";
		return false;
	}

	const auto* resource = source.Find_ObjectResource(base->bindings.front().targetId);

	if (!resource || resource->animated || !resource->sequenceInstanceId.empty())
	{
		status = "Mario clown face ball model resource is missing or incompatible.";
		return false;
	}

	CWorldSequenceDocument stagedDocument;
	stagedDocument.Reset_Empty("LV_LUT_MIDNIGHTC_ED");

	auto copiedResource = *resource;
	copiedResource.defaultMotionInstanceId.clear();
	stagedDocument.Get_ObjectResources().push_back(std::move(copiedResource));
	vector<MARIO_BOMB_EMITTER> stagedEmitters;

	for (const auto& binding : bindings)
	{
		const auto* marker = world.Find(binding.marker);
		const auto* arrival = world.Find(binding.arrival);
		const auto* exit = world.Find(binding.exit);

		if (!marker || !arrival || !exit || marker->eKind != WORLD_PLACEMENT_KIND::TRIGGER_BOX ||
			arrival->eKind != WORLD_PLACEMENT_KIND::TRIGGER_BOX || exit->eKind != WORLD_PLACEMENT_KIND::TRIGGER_BOX ||
			arrival->triggerEvents.size() != 1u ||
			arrival->triggerEvents.front().eKind != WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER)
		{
			status = string("Mario bomb published marker/lane is missing: ") + binding.marker;
			return false;
		}

		const float3_t start = marker->position;
		const auto& laneStart = arrival->triggerEvents.front().targetPosition;
		const auto distance = [&start](const float3_t& p)
		{
			return std::hypot(double(p.x) - start.x, double(p.z) - start.z);
		};
		const auto& finish = distance(laneStart) > distance(exit->position) ? laneStart : exit->position;
		const double length = distance(finish);

		// 판단 2. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(length) || length < .1 || length > 200.)
		{
			status = string("Mario bomb lane length is invalid: ") + binding.marker;
			return false;
		}

		MARIO_BOMB_EMITTER emitter;
		emitter.stage = binding.stage;
		emitter.start = start;
		emitter.finish = finish;
		// 표식의 고정 ID에서 난수 시퀀스와 발사 단계를 계산한다. 벡터 순서가 바뀌어도 결과를 유지한다.
		emitter.seed = MarioBomb::Seed(binding.marker);
		emitter.phaseMs = emitter.seed % MarioBomb::INTERVAL_MS;
		emitter.durationMs = static_cast<uint32_t>(std::ceil(length / MarioBomb::SPEED_MPS * 1000.));

		const auto slotCount = (emitter.durationMs + MarioBomb::INTERVAL_MS - 1u) / MarioBomb::INTERVAL_MS;

		if (!slotCount || slotCount > 32u)
		{
			status = string("Mario bomb slot budget exceeded: ") + binding.marker;
			return false;
		}

		WORLD_SEQUENCE_TEMPLATE flight;
		flight.sequenceId = string("sequence.mario.bomb.") + binding.marker;
		flight.displayName = string(binding.marker) + " / flying clown bomb";
		flight.category = "WorldObject";
		flight.durationMs = emitter.durationMs;
		flight.interpolation = WORLD_SEQUENCE_INTERPOLATION::LINEAR;
		WORLD_SEQUENCE_TRACK track;
		track.slotId = base->bindings.front().slotId;

		auto first = motion->tracks.front().keys.front();
		first.timeMs = 0u;
		first.visible = true;

		// 변환된 ClownFaceBall 모델은 코가 +X 방향을 향한다.
		// Keep world-up and turn that face into the actual flight direction;
		// 이렇게 회전하면 이동 방향이 어느 쪽이든 마리오 측면 카메라에 옆모습이 보인다.
		const float flightYaw =
			static_cast<float>(std::atan2(-(double(finish.z) - start.z), double(finish.x) - start.x));
		const vector_t flightRotation = XMQuaternionRotationAxis(XMVectorSet(0.f, 1.f, 0.f, 0.f), flightYaw);

		XMStoreFloat4(&first.rotationQuaternion, flightRotation);
		// 표시 키는 비대칭 메시를 바닥 중심에 맞춘다. 보정
		// 벡터도 함께 회전해 방향이 달라도 같은 발사선에 놓이게 한다.
		XMStoreFloat3(&first.positionOffset, XMVector3Rotate(XMLoadFloat3(&first.positionOffset), flightRotation));

		auto last = first;
		last.timeMs = emitter.durationMs;
		last.positionOffset.x += finish.x - start.x;
		last.positionOffset.z += finish.z - start.z;
		track.keys = {first, last};
		flight.tracks.push_back(std::move(track));
		stagedDocument.Get_Templates().push_back(flight);

		for (uint32_t slot = 0; slot < slotCount; ++slot)
		{
			WORLD_SEQUENCE_INSTANCE instance;
			instance.instanceId = MarioBomb::InstanceId(binding, slot);
			instance.templateId = flight.sequenceId;
			instance.position = start;
			instance.bindings = base->bindings;
			emitter.slots.push_back(instance.instanceId);
			emitter.births.push_back(-1);
			emitter.stoppedBirths.push_back(-1);
			stagedDocument.Get_Instances().push_back(std::move(instance));
		}

		stagedEmitters.push_back(std::move(emitter));
	}

	auto stagedPlayer = std::make_unique<CWorldSequencePlayer>();
	const auto targets = Make_WorldSequenceTargets();

	if (!stagedPlayer->Set_Document(stagedDocument, targets, status))
	{
		return false;
	}

	for (const auto& emitter : stagedEmitters)
	{
		if (!stagedPlayer->Prepare_InstanceResources(emitter.slots.front(), targets))
		{
			status = stagedPlayer->Get_Status();
			return false;
		}
	}

	if (m_pMarioBombPlayer)
	{
		m_pMarioBombPlayer->Stop_All(targets, true);
	}

	m_pMarioBombPlayer = std::move(stagedPlayer);
	m_MarioBombEmitters = std::move(stagedEmitters);
	status = "7 Mario bomb markers ready; 8000ms interval, 3m/s; Server contact and knockdown.";
	OutputDebugStringA(("[MarioBomb] " + status + "\n").c_str());

	return true;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_EncounterSequences(Level_KoukuSaydonArena.cpp)
void CLevel_KoukuSaydonArena::Update_MarioBombPresentation(
	const uint8_t stage, const uint32_t previousObservedTick, const double clockMs)
{
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	const auto tick = m_iMarioBombSnapshotTick;

	// 판단 1. 치명적인 충돌은 새 HUD의 마리오 상태를 먼저 해제할 수 있다.
	// 이번 프레임의 신뢰성 있는 STOP은 여전히 직전 무대에 속한다.
	if (!stage && m_iMarioBombStage && !player.iCurrentHp && m_pMarioBombPlayer)
	{
		Consume_MarioBombContactStops(clockMs);
	}

	if (stage != m_iMarioBombStage || clockMs < m_fMarioBombStageStartMs)
	{
		if (m_pMarioBombPlayer)
		{
			m_pMarioBombPlayer->Stop_All(Make_WorldSequenceTargets(), true);
		}

		for (auto& emitter : m_MarioBombEmitters)
		{
			std::fill(emitter.births.begin(), emitter.births.end(), -1);
			std::fill(emitter.stoppedBirths.begin(), emitter.stoppedBirths.end(), -1);
			emitter.failed = false;
		}

		m_iMarioBombStage = stage;
		// 진입과 첫 충돌 사이 스냅샷이 하나로 합쳐질 수 있다. 시간
		// 하한은 뒤늦은 스냅샷 대신 마지막으로 본 이전 무대에서 구한다.
		m_iMarioBombStageStartTick = previousObservedTick <= tick ? previousObservedTick : 0u;
		m_fMarioBombStageStartMs = clockMs;
		m_bMarioBombLoadAttempted = false;
	}

	if (!stage)
	{
		std::erase_if(
			m_PendingMarioBombContactStops,
			[tick](const auto& stop)
			{
				return stop.iServerTick <= tick;
			});
		return;
	}

	if (!m_pMarioBombPlayer)
	{
		if (m_bMarioBombLoadAttempted)
		{
			return;
		}

		m_bMarioBombLoadAttempted = true;
		string status;

		if (!Ready_MarioBombPresentation(status))
		{
			OutputDebugStringA(("[MarioBomb] " + status + "\n").c_str());
			return;
		}
	}

	const auto targets = Make_WorldSequenceTargets();

	Consume_MarioBombContactStops(clockMs);

	for (auto& emitter : m_MarioBombEmitters)
	{
		if (emitter.stage != stage || emitter.failed)
		{
			continue;
		}

		const auto count = static_cast<int64_t>(emitter.slots.size());

		for (int64_t slot = 0; slot < count; ++slot)
		{
			const auto& id = emitter.slots[static_cast<size_t>(slot)];
			const auto birth =
				MarioBomb::Birth(clockMs, emitter.phaseMs, static_cast<uint32_t>(slot), static_cast<uint32_t>(count));
			const double birthMs = double(birth) * MarioBomb::INTERVAL_MS + emitter.phaseMs;
			const double age = clockMs - birthMs;

			if (birth < 0 || age < 0. || age >= emitter.durationMs ||
				emitter.stoppedBirths[static_cast<size_t>(slot)] == birth)
			{
				if (m_pMarioBombPlayer->Is_Playing(id))
				{
					m_pMarioBombPlayer->Stop_Instance(id, targets, true);
				}

				emitter.births[static_cast<size_t>(slot)] = -1;
				continue;
			}

			if (emitter.births[static_cast<size_t>(slot)] != birth)
			{
				m_pMarioBombPlayer->Stop_Instance(id, targets, true);

				const float3_t heightOffset{0.f, MarioBomb::Bottom(emitter.seed, birth), 0.f};

				if (!m_pMarioBombPlayer->Play(id, targets, 1.f, heightOffset))
				{
					emitter.failed = true;
					break;
				}

				emitter.births[static_cast<size_t>(slot)] = birth;
			}

			if (!m_pMarioBombPlayer->Seek_InstanceToMs(id, static_cast<float>(age), targets, false))
			{
				emitter.failed = true;
				break;
			}
		}

		if (emitter.failed)
		{
			const auto status = m_pMarioBombPlayer->Get_Status();

			for (const auto& id : emitter.slots)
			{
				m_pMarioBombPlayer->Stop_Instance(id, targets, true);
			}

			OutputDebugStringA(("[MarioBomb] " + emitter.slots.front() + ": " + status + "\n").c_str());
		}
	}
}

bool_t CLevel_KoukuSaydonArena::Queue_MarioBombContactStop(const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& stopped)
{
	if (stopped.eOperation != WORLD_SEQUENCE_OPERATION::STOP || stopped.iRunEpoch ||
		!stopped.strSequenceInstanceId.starts_with("world.object.instance.mario.bomb."))
	{
		return false;
	}

	// 판단 1. stopped 항목을 m_PendingMarioBombContactStops 끝에 추가해 수집한 순서를
	// 보존한다.
	if (stopped.iStartTick && stopped.iServerTick >= stopped.iStartTick && m_PendingMarioBombContactStops.size() < 224u)
	{
		m_PendingMarioBombContactStops.push_back(stopped);
	}

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_MarioBombPresentation
void CLevel_KoukuSaydonArena::Consume_MarioBombContactStops(const double clockMs)
{
	const auto tick = m_Replication.Get_LastServerTick();
	const auto targets = Make_WorldSequenceTargets();

	// 판단 1. m_PendingMarioBombContactStops에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 pending에 이어 받는다.
	for (auto pending = m_PendingMarioBombContactStops.begin(); pending != m_PendingMarioBombContactStops.end();)
	{
		// 판단 1-1. 같은 수신 묶음 안에서도 신뢰성 있는 사건이 플레이어 스냅샷보다 먼저
		// 도착할 수 있다. 진입자의 무대는 해당 스냅샷을 받은 뒤 결정한다.
		if (pending->iServerTick > tick)
		{
			++pending;
			continue;
		}

		const auto stopped = *pending;
		pending = m_PendingMarioBombContactStops.erase(pending);

		if (stopped.iServerTick < m_iMarioBombStageStartTick)
		{
			continue;
		}

		for (auto& emitter : m_MarioBombEmitters)
		{
			if (emitter.stage != m_iMarioBombStage || emitter.failed)
			{
				continue;
			}

			const auto found = std::find(emitter.slots.begin(), emitter.slots.end(), stopped.strSequenceInstanceId);

			// 판단 1-2. emitter.slots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (found == emitter.slots.end())
			{
				continue;
			}

			const auto slot = static_cast<uint32_t>(found - emitter.slots.begin());
			const auto count = static_cast<uint32_t>(emitter.slots.size());
			const double hitMs = double(stopped.iServerTick) * (1000. / 30.);
			const auto birth = MarioBomb::Birth(hitMs, emitter.phaseMs, slot, count);
			const double birthMs = double(birth) * MarioBomb::INTERVAL_MS + emitter.phaseMs;
			const double age = hitMs - birthMs;

			if (birth < 0 || age < 0. || age >= emitter.durationMs ||
				stopped.iStartTick != MarioBomb::BirthTick(emitter.phaseMs, birth, 30u) ||
				birth <= emitter.stoppedBirths[slot])
			{
				break;
			}

			emitter.stoppedBirths[slot] = birth;

			// 판단 1-3. 충돌 확인이 이전 세대 만료 뒤나 같은 슬롯에서 다음 공을 시작한
			// 뒤에 도착할 수 있다. 새 세대의 공을 중지하지 않는다.
			if (emitter.births[slot] == birth)
			{
				m_pMarioBombPlayer->Stop_Instance(*found, targets, true);
				emitter.births[slot] = -1;
			}

			const float sampleAge = static_cast<float>((std::max)(0., clockMs - hitMs) * .001);
			f32_t effectSeconds = 0.f;

			if (CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(
					"effect.kouku.mario.flyingball.hit",
					effectSeconds) &&
				effectSeconds > 0.f && sampleAge >= effectSeconds)
			{
				break;
			}

			// 서버가 확인한 해당 공 세대의 접촉 자세에서 기존 충돌 이펙트를 재생한다.
			// 클라이언트 겹침이나 체력 변화로 접촉 위치를 추정하지 않는다.
			const float fraction = static_cast<float>(age / emitter.durationMs);
			const float x = emitter.start.x + (emitter.finish.x - emitter.start.x) * fraction;
			const float z = emitter.start.z + (emitter.finish.z - emitter.start.z) * fraction;
			const float y = emitter.start.y + MarioBomb::Bottom(emitter.seed, birth) + MarioBomb::RADIUS_M;
			EFFECT_LEVEL_PLACEMENT_SPAWN_DESC spawn;
			spawn.iLevelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
			spawn.strPlacementId = "mario.flying.hit:" + *found + ":" + std::to_string(stopped.iStartTick);
			spawn.strEffectAssetId = "effect.kouku.mario.flyingball.hit";
			spawn.iSpawnTick = stopped.iServerTick;
			spawn.fInitialSampleTimeSeconds = sampleAge;
			XMStoreFloat4x4(&spawn.RootWorld, XMMatrixTranslation(x, y, z));
			EFFECT_WORLD_ROOT_HANDLE handle;
			string status;

			if (!CEffectPresentationService::Spawn_LevelPlacement(spawn, handle, status))
			{
				OutputDebugStringA(("[MarioHit] " + status + "\n").c_str());
			}

			break;
		}
	}
}
NS_END

NS_BEGIN(Client::KoukuArenaWorldObjects)
bool Stage_WorldAliasScreenCompanions(
	const CWorldSequenceDocument& document,
	const vector<string>& ids,
	vector<WORLD_ALIAS_SCREEN_COMPANION>& companions,
	string& status)
{
	// 판단 1. ids에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
	for (const auto& id : ids)
	{
		const bool alias = std::any_of(
			document.Get_ObjectResources().begin(),
			document.Get_ObjectResources().end(),
			[&](const auto& row)
			{
				return row.modelAssetId.empty() && row.sequenceInstanceId == id;
			});

		if (alias)
		{
			WORLD_ALIAS_SCREEN_COMPANION row;
			row.instanceId = id;
			companions.push_back(std::move(row));
		}
	}

	// 판단 2. companions에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (companions.empty())
	{
		return true;
	}

	// 판단 3. 디스크에 실제 저장된 동반 리소스 참조를 읽는다. Object 미리보기는 열려 있는 초안을 저장하거나 다시 불러오지 않는다.
	for (const auto& path :
		 {CKoukuSaydonCompositionDocument::Resolve_Path(), CKoukuSaydonCompositionDocument::Resolve_SequencePath()})
	{
		CKoukuSaydonCompositionDocument composition(path);

		if (!composition.Reload(status))
		{
			return false;
		}

		const auto& saved = composition.Get_LastGood();

		for (auto& companion : companions)
		{
			for (const auto& world : saved.Worlds)
			{
				// 판단 3-1. 이번 순회의 ID 기준은 companion이다. world.strSequenceInstanceId 값이 다르면 이 항목을 건너뛴다.
				if (world.strSequenceInstanceId != companion.instanceId || world.strCompanionEffectResourceId.empty())
				{
					continue;
				}

				const auto resource = std::find_if(
					saved.PresentationResources.begin(),
					saved.PresentationResources.end(),
					[&](const auto& row)
					{
						return row.strResourceId == world.strCompanionEffectResourceId;
					});

				// 판단 3-2. saved.PresentationResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (resource == saved.PresentationResources.end() ||
					resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT)
				{
					status =
						"Object alias companion Effect resource is unavailable: " + world.strCompanionEffectResourceId;
					return false;
				}

				if (!companion.resource.strAssetId.empty() &&
					(companion.resource.strAssetId != resource->strAssetId ||
					 companion.resource.strResourceKind != resource->strResourceKind))
				{
					status = "Object alias has conflicting saved companion Effects: " + companion.instanceId;
					return false;
				}

				companion.resource = *resource;
			}
		}
	}

	std::erase_if(
		companions,
		[](const auto& row)
		{
			return row.resource.strAssetId.empty();
		});

	for (auto& companion : companions)
	{
		const auto* instance = document.Find_Instance(companion.instanceId);
		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		// 판단 4. instance->playbackSpeed가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!sequence || !instance->enabled || !sequence->durationMs || !std::isfinite(instance->playbackSpeed) ||
			instance->playbackSpeed <= 0.f)
		{
			status = "Object alias companion has no valid motion clock: " + companion.instanceId;
			return false;
		}

		const auto& kind = companion.resource.strResourceKind;

		if ((kind != "GROUP" && kind != "LEAF") ||
			!CEffectV2Catalog::Get().Load_ResourceSnapshot(
				kind == "GROUP" ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF,
				companion.resource.strAssetId,
				companion.snapshot,
				status))
		{
			if (kind != "GROUP" && kind != "LEAF")
			{
				status = "Object alias screen preview needs a saved V2 Leaf or Group.";
			}

			return false;
		}

		if (companion.snapshot->Get_Documents().empty() || !std::all_of(
															   companion.snapshot->Get_Documents().begin(),
															   companion.snapshot->Get_Documents().end(),
															   [](const auto& leaf)
															   {
																   return leaf.eType == EFFECT_V2_TYPE::SCREEN_POST;
															   }))
		{
			status =
				"Object alias companion includes a world Effect; play its complete Composition to preserve that anchor.";
			return false;
		}

		companion.startDelayMs = float(instance->startDelayMs);
		companion.playbackSpeed = instance->playbackSpeed;
		companion.durationMs = float(sequence->durationMs);
	}

	return true;
}
NS_END

NS_BEGIN(Client)
// 직접 호출 · CLevel_KoukuSaydonArena::Debug_ActivateGate(Level_KoukuSaydonArena.cpp)
bool_t CLevel_KoukuSaydonArena::Debug_PrepareGateObjects(const size_t gateIndex, string& status)
{
	// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "Kouku.GateObjects.Prepare");
	auto staged = std::make_unique<GATE_OBJECT_PRESENTATION>();
	staged->gateIndex = gateIndex;

	if (gateIndex != 0u && gateIndex != 2u)
	{
		m_pPendingGateObjects = std::move(staged);
		status.clear();
		return true;
	}

	const auto& document = m_SequencePlayer.Get_Document();
	staged->player = std::make_unique<CWorldSequencePlayer>();

	auto targets = Make_WorldSequenceTargets();
	targets.objectPreparationOwner = staged->player.get();

	if (gateIndex == 0u)
	{
		const string bookId = "world.sequence.instance.kouku.gate1.authored.book";
		const auto* book = document.Find_Instance(bookId);

		if (!book || !book->enabled || book->motionEnd != WORLD_SEQUENCE_MOTION_END::HOLD ||
			book->bindings.size() != 1u ||
			book->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			book->bindings.front().targetId != "world.object.kouku.popup.book")
		{
			status = "Gate 1 requires its saved popup book HOLD motion.";
			return false;
		}

		staged->instances.emplace_back(bookId, 0.f);

		// 판단 1. 기존 Sequence의 끝과 같게 펼치는 사본을 완성된
		// 사본으로 교체한다. 두 사본을 같이 유지하면 바닥이 겹쳐 보인다.
		for (uint64_t id = 41u; id <= 176u; ++id)
		{
			auto* entry = CWorldSequencePlayer::Find_Placement(*targets.pPlacements, id);
			bool_t visible = false;

			// 판단 1-1. staged->visibility.push_back도 visible를 사용하므로 먼저 Try_GetRuntimeVisible의 결과를 확인한다. 이 경우에는
			// false를 반환한다.
			if (!entry || !CMapAssetManager::Try_GetRuntimeVisible(*entry, visible))
			{
				status = "Gate 1 unfolding placement is unavailable: " + std::to_string(id);
				return false;
			}

			staged->visibility.push_back({id, visible, false});
		}

		// 판단 2. staged->visibility에 넣을 값은 KOUKU_ARENA_HIDDEN_PLACEMENT_IDS의 각 항목에서 가져온다.
		for (const uint64_t id : KOUKU_ARENA_HIDDEN_PLACEMENT_IDS)
		{
			auto* entry = CWorldSequencePlayer::Find_Placement(*targets.pPlacements, id);

			if (!entry)
			{
				continue; // 로더가 선언한 범위로 이 준비에 포함될 대상을 정한다.
			}

			bool_t visible = false;

			// 판단 2-1. staged->visibility.push_back도 visible를 사용하므로 먼저 Try_GetRuntimeVisible의 결과를 확인한다. 이 경우에는
			// false를 반환한다.
			if (!CMapAssetManager::Try_GetRuntimeVisible(*entry, visible))
			{
				status = "Gate 1 standing placement visibility is unavailable: " + std::to_string(id);
				return false;
			}

			staged->visibility.push_back({id, visible, true});
		}

		if (staged->visibility.size() == 136u)
		{
			status = "Gate 1 standing arena is outside the loaded map scope.";
			return false;
		}

		const auto legacy = m_DeployRuntime.Find(7u);

		if (legacy && legacy->Is_AnimationAuthoringPreviewActive())
		{
			status = "Gate 1 legacy book is already owned by an animation preview.";
			return false;
		}
	}
	else
	{
		const auto* group = document.Find_ObjectResource("world.object.group.kouku.g3.outer_fire");

		// 판단 3. group의 멤버 motionInstanceIds에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!group || group->motionInstanceIds.size() != 6u)
		{
			status = "Gate 3 requires the saved 3-gate outer fire Object group with six motions.";
			return false;
		}

		for (const auto& id : group->motionInstanceIds)
		{
			const auto* instance = document.Find_Instance(id);

			if (!instance || !instance->enabled || instance->motionEnd != WORLD_SEQUENCE_MOTION_END::LOOP)
			{
				status = "Gate 3 outer fire requires six enabled LOOP motions: " + id;
				return false;
			}

			staged->instances.emplace_back(id, 0.f);
		}
	}

	vector<string> playbackIds;

	for (const auto& [id, clock] : staged->instances)
	{
		playbackIds.push_back(id);
	}

	CWorldSequenceDocument playback;

	if (!document.Build_PlaybackSubset(playbackIds, playback, status) ||
		!staged->player->Set_Document(playback, targets, status))
	{
		return false;
	}

	// 판단 4. 준비 중인 플레이어는 Set_Document 성공 뒤 문서를 소유한다.
	// 그 후에 HOLD 끝점을 찾아 책을 최종 자세로 사전 준비한다.
	if (gateIndex == 0u)
	{
		for (auto& [id, clock] : staged->instances)
		{
			clock = staged->player->Get_InstanceElapsedSpanMs(id);

			// 판단 4-1. clock가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(clock) || clock <= 0.f)
			{
				status = "Gate 1 book HOLD endpoint is unavailable: " + id;
				return false;
			}
		}
	}

	map<string, pair<string, uint32_t>> cloneCounts;

	for (const auto& [id, clock] : staged->instances)
	{
		const auto* instance = document.Find_Instance(id);
		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		// 판단 5. clock가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!sequence || !std::isfinite(clock) || clock < 0.f || instance->bindings.size() != 1u ||
			instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			status = "Gate Object motion must have one model resource and a valid clock: " + id;
			return false;
		}

		if (!Can_StartCompositionWorld(id, status, &document))
		{
			return false;
		}

		// 판단 6. staged->player->Prewarm_ObjectInstances도 targets를 사용하므로 먼저 Prepare_InstanceResources의 결과를
		// 확인한다. 이 경우에는 false를 반환한다.
		if (!staged->player->Prepare_InstanceResources(id, targets))
		{
			status = "Gate Object preparation failed: " + staged->player->Get_Status();
			return false;
		}

		auto& count = cloneCounts[instance->bindings.front().targetId];
		count.first = id;
		count.second += sequence->objectMotion.EmissionCount();
	}

	// 시계 방향(CW)과 반시계 방향(CCW) 방출이 같은 리소스 풀을 사용한다. 동시에 나오는 방출 수만큼 미리 확보한다.
	for (const auto& [objectId, count] : cloneCounts)
	{
		if (!staged->player->Prewarm_ObjectInstances(count.first, count.second, targets))
		{
			status = "Gate Object clone preparation failed: " + staged->player->Get_Status();
			return false;
		}
	}

	if (gateIndex == 0u)
	{
		for (const auto& [id, clock] : staged->instances)
		{
			if (!staged->player->Prewarm_HiddenObjectPose(id, clock, targets))
			{
				status = "Gate Object endpoint preparation failed: " + staged->player->Get_Status();
				return false;
			}
		}
	}

	m_pPendingGateObjects = std::move(staged);
	status.clear();

	return true;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Commit_GatePresentation(Level_KoukuSaydonArena.cpp)
bool_t CLevel_KoukuSaydonArena::Debug_CommitGateObjects(const size_t gateIndex, string& status)
{
	// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "Kouku.GateObjects.Commit");
	if (!m_pPendingGateObjects || m_pPendingGateObjects->gateIndex != gateIndex)
	{
		status = "Gate Object activation has no matching prepared stage.";
		return false;
	}

	Debug_StopCompositionWorldPreview();
	Debug_StopWorldObjectPreview();

	// 이 소유자를 중지한 뒤에도 시네마틱이 기존 책을 숨길 수 있다.
	// 나가는 책을 다시 시작하지 않고 최초 기준 상태를 인계한다.
	const auto cinematicLegacyBook =
		m_pGateObjects && m_pGateObjects->suspended && m_pServerRaidCinematicBorrowedGateObjects == m_pGateObjects.get()
			? m_pGateObjects->previousLegacyBook
			: optional<DEPLOY_PROP_STATE>{};

	if (m_pGateObjects && !Debug_ReleaseGateObjectPresentation(*m_pGateObjects, status))
	{
		return false;
	}

	auto staged = std::move(m_pPendingGateObjects);
	const auto rollback = [&]()
	{
		if (m_pGateObjects)
		{
			string restore;

			if (!Debug_StartGateObjectPresentation(*m_pGateObjects, restore))
			{
				status += " / Previous gate restore: " + restore;
			}
		}

		return false;
	};

	// 판단 1. 이전 관문을 해제한 뒤 기준을 기록한다. 이후 중지할 때는
	// 앞 관문에서 빌렸던 모습이 아닌 원래 장면을 복구한다.
	for (auto& row : staged->visibility)
	{
		auto* entry = CWorldSequencePlayer::Find_Placement(m_MapAssetManager.Get_MutablePlacements(), row.placementId);

		if (!entry || !CMapAssetManager::Try_GetRuntimeVisible(*entry, row.previous))
		{
			status = "Gate Object baseline capture failed: " + std::to_string(row.placementId);
			return rollback();
		}
	}

	if (const auto book = m_DeployRuntime.Find(7u))
	{
		const bool inheritedCinematicHide = cinematicLegacyBook && book->Get_State() == DEPLOY_PROP_STATE::DESPAWNED;

		if (gateIndex == 0u)
		{
			staged->previousLegacyBook = inheritedCinematicHide ? *cinematicLegacyBook : book->Get_State();
		}
		else if (
			inheritedCinematicHide && book->Get_State() != *cinematicLegacyBook &&
			!m_DeployRuntime.Set_State(7u, *cinematicLegacyBook))
		{
			status = "Gate Object cinematic book restore failed: " + m_DeployRuntime.Get_Status();
			return rollback();
		}
	}

	if (!Debug_StartGateObjectPresentation(*staged, status))
	{
		return rollback();
	}

	m_pGateObjects = std::move(staged);
	status.clear();

	return true;
}

// m_pPendingGateObjects이 보유한 객체 참조를 해제한다.
void CLevel_KoukuSaydonArena::Debug_CancelGateObjects()
{
	m_pPendingGateObjects.reset();
}

// state.suspended에 false 값을 기록한다. m_DeployRuntime.Set_State에 7u, DEPLOY_PROP_STATE::DESPAWNED를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Debug_StartGateObjectPresentation(GATE_OBJECT_PRESENTATION& state, string& status)
{
	// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "Kouku.GateObjects.Activate");
	// 판단 1. 이미 재생 중인 관문 객체를 다시 시작하지 않는다. 중지 상태에서 여러 시퀀스를 재개하다 실패하면 복원
	// 결과까지 확인해 부분 실행을 남기지 않게 한다.
	if (!state.suspended)
	{
		return true;
	}

	auto targets = Make_WorldSequenceTargets();
	targets.objectPreparationOwner = state.player.get();
	state.suspended = false;

	const auto fail = [&]()
	{
		const auto failure = status;
		string restore;

		if (!Debug_ReleaseGateObjectPresentation(state, restore))
		{
			status = failure + " / " + restore;
		}

		return false;
	};

	for (const auto& [id, clock] : state.instances)
	{
		if (!state.player->Play(id, targets) || !state.player->Seek_InstanceToMs(id, clock, targets))
		{
			status = "Gate Object start failed: " + state.player->Get_Status();
			return fail();
		}
	}

	for (const auto& row : state.visibility)
	{
		auto* entry = CWorldSequencePlayer::Find_Placement(*targets.pPlacements, row.placementId);

		if (!entry || !CMapAssetManager::Set_RuntimeVisible(*entry, row.applied))
		{
			status = "Gate Object visibility apply failed: " + std::to_string(row.placementId);
			return fail();
		}
	}

	if (state.previousLegacyBook && !m_DeployRuntime.Set_State(7u, DEPLOY_PROP_STATE::DESPAWNED))
	{
		status = "Gate Object legacy book hide failed: " + m_DeployRuntime.Get_Status();
		return fail();
	}

	return true;
}

// state.suspended에 true 값을 기록한다. state.player->Stop_All에 targets, true를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Debug_ReleaseGateObjectPresentation(GATE_OBJECT_PRESENTATION& state, string& status)
{
	// 판단 1. 이미 중단한 연출은 다시 해제할 필요가 없다. 활성 인스턴스 시각과 배치 표시 상태를 기준으로 정리해 이후
	// 재개가 이전 무대를 복원할 수 있게 한다.
	if (state.suspended)
	{
		return true;
	}

	auto targets = Make_WorldSequenceTargets();
	targets.objectPreparationOwner = state.player.get();

	if (state.player)
	{
		for (auto& [id, clock] : state.instances)
		{
			(void)state.player->Try_GetElapsedMs(id, clock);
		}

		state.player->Stop_All(targets, true);
	}

	bool restored = true;

	for (const auto& row : state.visibility)
	{
		auto* entry = CWorldSequencePlayer::Find_Placement(*targets.pPlacements, row.placementId);
		bool_t visible = false;

		if (entry && (!CMapAssetManager::Try_GetRuntimeVisible(*entry, visible) ||
					  (visible == row.applied && visible != row.previous &&
					   !CMapAssetManager::Set_RuntimeVisible(*entry, row.previous))))
		{
			restored = false;
		}
	}

	if (state.previousLegacyBook)
	{
		const auto book = m_DeployRuntime.Find(7u);

		if (book && book->Get_State() == DEPLOY_PROP_STATE::DESPAWNED &&
			book->Get_State() != *state.previousLegacyBook && !m_DeployRuntime.Set_State(7u, *state.previousLegacyBook))
		{
			restored = false;
		}
	}

	if (!restored)
	{
		status = "Gate Object previous visibility/state restore is pending.";
		return false;
	}

	state.suspended = true;

	return true;
}
NS_END

#ifdef _DEBUG
bool_t CLevel_KoukuSaydonArena::Debug_DespawnFireObjects(string& outStatus)
{
	if (Is_DebugGatePending() || m_PlayerController.Is_DebugPlayerPlacementPending())
	{
		outStatus = m_strDebugGateStatus = "Wait for the pending gate request before despawning fire.";
		return false;
	}

	// 판단 1. 보스가 사라지면 활성 관문 인덱스는 지워져도 관문 불꽃의 소유자는 남을 수 있다.
	if (!m_pGateObjects || m_pGateObjects->gateIndex != 2u)
	{
		outStatus = m_strDebugGateStatus = "No gate-entry outer fire objects are active.";
		return true;
	}

	if (!Debug_ReleaseGateObjectPresentation(*m_pGateObjects, outStatus))
	{
		m_strDebugGateStatus = outStatus;
		return false;
	}

	// 불꽃 소유자를 정리해 이후 관문 활성화가 롤백돼도 이 불꽃이 다시 시작되지 않게 한다.
	m_pWorldObjectPreviewBorrowedGateObjects = nullptr;
	m_pGateObjects.reset();
	outStatus = m_strDebugGateStatus = "Gate 3 outer fire despawned. Activate Gate 3 again to restore it.";

	return true;
}

#endif

NS_BEGIN(Client)
bool_t CLevel_KoukuSaydonArena::Begin_ServerRaidCinematicPresentation(string& status)
{
	if (!Begin_ServerEncoreView(status))
	{
		return false;
	}

	if (!m_ServerRaidEnvironmentBaseline)
	{
		// 판단 1. m_pPendingGateObjects의 멤버 gateIndex에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!m_pPendingGateObjects || !m_pPendingGateObjects->serverRaidPrepared)
		{
			status = "Raid cinematic requires its prepared gate environment.";
			return false;
		}

		// 시퀀스가 장면 기준을 저장하기 전에 전투 환경을 준비한다. 숏별 저작
		// 프로필이 이를 덮어쓸 수 있고 완료 후에는 같은 전투 환경 소유자로 돌아온다.
		m_ServerRaidEnvironmentBaseline = SERVER_RAID_ENVIRONMENT_BASELINE{
			m_iGateLightingIndex,
			m_strGatePresentationProfileId,
			m_pGateMapLightPresentation,
			m_GateMapLightSource};
		m_iGateLightingIndex = m_pPendingGateObjects->gateIndex;
		m_strGatePresentationProfileId = m_iGateLightingIndex == 0u   ? "scene.koukusaydon.g1.book-open.v1"
										 : m_iGateLightingIndex == 2u ? "scene.koukusaydon.g3.dark.v1"
																	  : "";
		m_pGateMapLightPresentation = m_pPendingGateMapLights;
		m_GateMapLightSource = m_PendingGateMapLightSource;
	}

	if (m_pServerRaidCinematicBorrowedGateObjects)
	{
		if (m_pServerRaidCinematicBorrowedGateObjects == m_pGateObjects.get())
		{
			return true;
		}

		m_pServerRaidCinematicBorrowedGateObjects = nullptr;
	}

	if (!m_pGateObjects || m_pGateObjects->gateIndex != 0u || m_pGateObjects->suspended)
	{
		return true;
	}

	auto* previous = m_pGateObjects.get();

	if (!Debug_SetGateObjectsSuspended(true, status))
	{
		return false;
	}

	m_pServerRaidCinematicBorrowedGateObjects = previous;

	// 판단 2. G1 소유자가 반환되면 기존 Deploy 기준이 복구된다. 새
	// 저작 책이 이를 대체하므로 점유하는 동안 이전 사본은 숨긴다.
	if (const auto book = m_DeployRuntime.Find(7u); book && book->Get_State() != DEPLOY_PROP_STATE::DESPAWNED &&
													!m_DeployRuntime.Set_State(7u, DEPLOY_PROP_STATE::DESPAWNED))
	{
		const auto failure = "Raid cinematic legacy book hide failed: " + m_DeployRuntime.Get_Status();
		string restore;
		status = End_ServerRaidCinematicPresentation(true, restore) ? failure : failure + " / " + restore;
		return false;
	}

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Begin_ServerRaidCinematicPresentation
bool_t CLevel_KoukuSaydonArena::End_ServerRaidCinematicPresentation(const bool_t restorePrevious, string& status)
{
	if (m_ServerEncoreView)
	{
		// 성공한 시네마틱을 끝내기 전에 CMainApp이 다음 관문을 확정한다. 여기서
		// 유지 상태를 풀어 앞선 카메라 행의 남은 시간이 먼저 해제하지 않게 한다.
		m_ServerEncoreView.reset();
		Stop_CompositionCamera(restorePrevious);
	}

	if (restorePrevious && m_pPendingGateObjects && m_pPendingGateObjects->serverRaidPrepared)
	{
		Debug_CancelGateObjects();
		m_pPendingGateMapLights.reset();
		m_PendingGateMapLightSource.reset();
	}

	if (m_ServerRaidEnvironmentBaseline)
	{
		if (restorePrevious)
		{
			m_iGateLightingIndex = m_ServerRaidEnvironmentBaseline->gateLightingIndex;
			m_strGatePresentationProfileId = m_ServerRaidEnvironmentBaseline->profileId;
			m_pGateMapLightPresentation = m_ServerRaidEnvironmentBaseline->lights;
			m_GateMapLightSource = m_ServerRaidEnvironmentBaseline->source;
		}

		m_ServerRaidEnvironmentBaseline.reset();
	}

	if (!m_pServerRaidCinematicBorrowedGateObjects)
	{
		return true;
	}

	// 판단 1. 새 관문이 확정됐으면 이전 관문의 소유자를 다시 활성화하지
	// 않는다. 실패·중단 때는 정확히 빌렸던 소유자만 재개한다.
	if (restorePrevious && m_pServerRaidCinematicBorrowedGateObjects == m_pGateObjects.get() &&
		!Debug_SetGateObjectsSuspended(false, status))
	{
		return false;
	}

	m_pServerRaidCinematicBorrowedGateObjects = nullptr;

	return true;
}

// Release Action Workbench도 기존 Level 소유 WORLD preview를 사용하며 Stop에서 차용 상태를 복원한다.
// 직접 호출 · CWorldObjectTool::Begin_EffectPreview(WorldObjectTool.cpp)
bool_t CLevel_KoukuSaydonArena::Debug_BeginWorldObjectPreview(
	const CWorldSequenceDocument& document,
	const string& instanceId,
	string& status,
	const bool_t previewAtCharacter,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement)
{
	if (m_SequencePlayer.Has_ActiveInstances() || !m_CompositionWorldPreviewCues.empty())
	{
		status = "Stop the active pattern/world preview before previewing this object.";
		return false;
	}

	const auto* group = document.Find_ObjectResource(instanceId);
	const bool isGroup = group && !group->motionInstanceIds.empty();
	vector<string> ids = isGroup ? group->motionInstanceIds : vector<string>{instanceId};

	if (isGroup)
	{
		std::erase_if(
			ids,
			[&document](const auto& id)
			{
				const auto* motion = document.Find_Instance(id);

				return motion && !motion->enabled;
			});
	}

	// 판단 1. ids에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (ids.empty())
	{
		status = "Object group has no enabled motions.";
		return false;
	}

	for (const auto& id : ids)
	{
		if (!Can_StartCompositionWorld(id, status, &document))
		{
			return false;
		}
	}

	vector<WORLD_ALIAS_SCREEN_COMPANION> companions;

	if (!Stage_WorldAliasScreenCompanions(document, ids, companions, status))
	{
		return false;
	}

	string previewNotice;

	// 판단 2. 화면 전용 동반 연출은 맵·카메라 위치와 독립적이다. 현재
	// 별칭의 실제 배경이 활성 맵 범위 밖이어도 미리 볼 수 있다.
	if (ids.size() == 1u && companions.size() == 1u)
	{
		const auto* instance = document.Find_Instance(ids.front());
		const bool mapAlias = instance && instance->anchorKind == "WORLD" && !instance->bindings.empty() &&
							  std::all_of(
								  instance->bindings.begin(),
								  instance->bindings.end(),
								  [](const auto& binding)
								  {
									  uint64_t placementId = 0u;

									  return binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT &&
											 CWorldSequencePlayer::Try_ParseTargetId(binding, placementId);
								  });
		float3_t baseline;

		if (mapAlias && (previewAtCharacter || !Try_GetWorldSequencePlacementBaseline(*instance, baseline)))
		{
			// 화면 companion은 자체 viewport 소비자다. near-character 시청을 위해
			// 실제 맵 커튼을 이동하거나 그 맵의 가시성을 빌리지 않는다.
			previewNotice = "Screen companion only; shared map placements stay at their saved location.";
			ids.clear();
		}
	}

	const auto targets = Make_WorldSequenceTargets();
	auto staged = std::make_unique<CWorldSequencePlayer>();

	// 판단 3. ids에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!ids.empty() && !staged->Set_Document(document, targets, status))
	{
		status = staged->Get_Status();
		return false;
	}

	for (const auto& id : ids)
	{
		if (!staged->Validate_ObjectPlacement(id, placement, status))
		{
			return false;
		}
	}

	for (const auto& id : ids)
	{
		if (!staged->Prepare_InstanceResources(id, targets))
		{
			status = staged->Get_Status();
			return false;
		}
	}

	float3_t previewOffset{};
	const auto* instance = ids.empty() ? nullptr : document.Find_Instance(ids.front());

	if (previewAtCharacter && instance && instance->anchorKind == "WORLD")
	{
		float3_t previewPosition{}, baseline{};

		if (!CWorldSequencePlayer::Try_GetObjectPreviewOrigin(document, instanceId, baseline, status) ||
			!Try_Get_AuthoringForwardPlacement(previewPosition, status))
		{
			return false;
		}

		previewOffset = {
			previewPosition.x - baseline.x,
			previewPosition.y - baseline.y,
			previewPosition.z - baseline.z};
	}

	// 미리보기 오프셋은 저장한 맵 기준점과 배치된 커튼·룰렛을
	// 바꾸지 않는다. 리소스와 미리보기 위치를 모두 검증하고 모델 전용 그룹은
	// 독립 인스턴스를 준비한 뒤 기존 표현을 반환한다.
	// 같은 오프셋을 적용해 멤버 간 상대 위치를 유지한다.
	const bool isolatedObjects = std::all_of(
		ids.begin(),
		ids.end(),
		[&](const auto& id)
		{
			const auto* motion = document.Find_Instance(id);

			return motion && !motion->bindings.empty() &&
				   std::all_of(
					   motion->bindings.begin(),
					   motion->bindings.end(),
					   [](const auto& binding)
					   {
						   return binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE;
					   });
		});
	vector<WORLD_OBJECT_PREVIEW_SCREEN_EFFECT> stagedEffects;
	const auto rollback = [&]()
	{
		staged->Stop_All(targets, true);

		for (const auto& effect : stagedEffects)
		{
			CEffectV2Runtime::Stop_Group(effect.handle);
		}
	};

	// 판단 4. stagedEffects에 넣을 값은 companions의 각 항목에서 가져온다.
	for (const auto& companion : companions)
	{
		EFFECT_V2_GROUP_PLAYBACK_DESC playback;

		XMStoreFloat4x4(&playback.PivotWorld, XMMatrixIdentity());
		playback.fDurationSeconds = companion.durationMs * .001f;
		playback.fInitialAgeSeconds = companion.startDelayMs > 0.f ? playback.fDurationSeconds : 0.f;
		playback.bProductOwned = true;
		playback.bExternalClock = true;
		uint32_t handle = 0u;

		if (companion.resource.strResourceKind == "GROUP")
		{
			const auto* groupResource = companion.snapshot->Find_Group(companion.resource.strAssetId);

			if (groupResource)
			{
				handle =
					CEffectV2Runtime::Play_Group(*groupResource, companion.snapshot, playback, m_pDevice, m_pContext);
			}
		}
		else
		{
			handle = CEffectV2Runtime::Play_Leaf(
				companion.resource.strAssetId,
				companion.snapshot,
				playback,
				m_pDevice,
				m_pContext);
		}

		if (!handle)
		{
			status = CEffectV2Runtime::Last_Error();
			rollback();
			return false;
		}

		stagedEffects.push_back({handle, companion.startDelayMs, companion.playbackSpeed, companion.durationMs});

		if (!CEffectV2Runtime::Sample_Group(handle, playback.fInitialAgeSeconds, true, m_pDevice, m_pContext))
		{
			status = CEffectV2Runtime::Last_Error();
			rollback();
			return false;
		}
	}

	if (!isGroup && !isolatedObjects)
	{
		Debug_StopWorldObjectPreview();
	}

	for (const auto& id : ids)
	{
		if (!staged->Play(id, targets, 1.f, previewOffset, 0u, placement))
		{
			status = staged->Get_Status();
			rollback();
			return false;
		}
	}

	if (isolatedObjects)
	{
		for (const auto& id : ids)
		{
			if (!staged->Seek_InstanceToMs(id, 0.f, targets))
			{
				status = staged->Get_Status();
				rollback();
				return false;
			}
		}
	}

	GATE_OBJECT_PRESENTATION* borrowedGateObjects = nullptr;

	if (m_pGateObjects && m_pGateObjects->gateIndex == 2u && m_pGateObjects->player &&
		(!m_pGateObjects->suspended || m_pWorldObjectPreviewBorrowedGateObjects == m_pGateObjects.get()))
	{
		const auto& gateDocument = m_pGateObjects->player->Get_Document();
		const bool previewsGateFire = std::any_of(
			ids.begin(),
			ids.end(),
			[&](const auto& id)
			{
				const auto* previewInstance = document.Find_Instance(id);

				return previewInstance &&
					   std::any_of(
						   m_pGateObjects->instances.begin(),
						   m_pGateObjects->instances.end(),
						   [&](const auto& gateMotion)
						   {
							   const auto* gateInstance = gateDocument.Find_Instance(gateMotion.first);

							   return gateMotion.first == id ||
									  (gateInstance && gateInstance->templateId == previewInstance->templateId);
						   });
			});

		if (previewsGateFire)
		{
			borrowedGateObjects = m_pGateObjects.get();
		}
	}

	// 판단 5. 편집할 때 중지된 동일 소유자의 점유를 인계해 복제본을 재시작하지
	// 않는다. 위의 준비가 실패하면 이전 미리보기와 빌린 상태를 보존한다.
	if (borrowedGateObjects && m_pWorldObjectPreviewBorrowedGateObjects == borrowedGateObjects)
	{
		m_pWorldObjectPreviewBorrowedGateObjects = nullptr;
	}

	if (isGroup || isolatedObjects)
	{
		Debug_StopWorldObjectPreview();
	}

	if (borrowedGateObjects)
	{
		if (!Debug_ReleaseGateObjectPresentation(*borrowedGateObjects, status))
		{
			rollback();
			return false;
		}

		m_pWorldObjectPreviewBorrowedGateObjects = borrowedGateObjects;
	}

	m_pWorldObjectPreview = std::move(staged);
	m_WorldObjectPreviewInstances = std::move(ids);
	m_WorldObjectPreviewScreenEffects = std::move(stagedEffects);
	m_strWorldObjectPreviewNotice = std::move(previewNotice);

	return Debug_SampleWorldObjectPreview(0.f, status);
}

// 호출 위치 · CLevel_KoukuSaydonArena::Debug_BeginWorldObjectPreview
// 입력 clockMs와 id를 m_pWorldObjectPreview->Seek_InstanceToMs에 전달한다.
bool_t CLevel_KoukuSaydonArena::Debug_SampleWorldObjectPreview(const f32_t clockMs, string& status)
{
	// 판단 1. clockMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pWorldObjectPreview || !std::isfinite(clockMs) || clockMs < 0.f)
	{
		status = "World Object preview is not active.";
		return false;
	}

	for (const auto& id : m_WorldObjectPreviewInstances)
	{
		if (!m_pWorldObjectPreview->Seek_InstanceToMs(id, clockMs, Make_WorldSequenceTargets()))
		{
			status = m_pWorldObjectPreview->Get_Status();
			Debug_StopWorldObjectPreview();
			return false;
		}
	}

	for (const auto& effect : m_WorldObjectPreviewScreenEffects)
	{
		const float sourceMs =
			clockMs < effect.startDelayMs ? effect.durationMs : (clockMs - effect.startDelayMs) * effect.playbackSpeed;

		if (!CEffectV2Runtime::Sample_Group(effect.handle, sourceMs * .001f, true, m_pDevice, m_pContext))
		{
			status = "Object screen companion sampling failed: " + CEffectV2Runtime::Last_Error();
			Debug_StopWorldObjectPreview();
			return false;
		}
	}

	status = std::to_string(m_WorldObjectPreviewInstances.size()) + " motion(s), " +
			 std::to_string(m_WorldObjectPreviewScreenEffects.size()) + " screen companion(s). ";

	// 판단 2. m_WorldObjectPreviewInstances에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_WorldObjectPreviewInstances.empty())
	{
		status += m_pWorldObjectPreview->Get_ObjectSampleStatus(m_WorldObjectPreviewInstances.front());
	}

	if (!m_strWorldObjectPreviewNotice.empty())
	{
		status += m_strWorldObjectPreviewNotice;
	}

	return true;
}

void CLevel_KoukuSaydonArena::Debug_StopWorldObjectPreview()
{
	if (m_pWorldObjectPreview)
	{
		m_pWorldObjectPreview->Stop_All(Make_WorldSequenceTargets(), true);
	}

	m_pWorldObjectPreview.reset();
	m_WorldObjectPreviewInstances.clear();

	for (const auto& effect : m_WorldObjectPreviewScreenEffects)
	{
		CEffectV2Runtime::Stop_Group(effect.handle);
	}

	m_WorldObjectPreviewScreenEffects.clear();
	m_strWorldObjectPreviewNotice.clear();
	auto* borrowedGateObjects = m_pWorldObjectPreviewBorrowedGateObjects;

	m_pWorldObjectPreviewBorrowedGateObjects = nullptr;

	// 판단 1. 보스 제거·관문 교체는 소유자를 반환하기 전에 이 식별자를 무효화한다.
	if (borrowedGateObjects && m_pGateObjects.get() == borrowedGateObjects && borrowedGateObjects->gateIndex == 2u)
	{
		string restore;

		if (!Debug_StartGateObjectPresentation(*borrowedGateObjects, restore))
		{
			m_strDebugGateStatus = "Gate 3 outer fire restore after object preview failed: " + restore;
			OutputDebugStringA(("[KoukuGateObjects] " + m_strDebugGateStatus + "\n").c_str());
		}
	}
}

void CLevel_KoukuSaydonArena::Debug_DrawWorldObjectColliderPreview() const
{
#ifdef _DEBUG
	// 판단 1. WorldObjectTool의 Preview는 유지하되 Release 화면에 충돌체 wire를 제출하지 않는다.
	if (!m_pWorldObjectPreview)
	{
		return;
	}
	vector<CWorldSequencePlayer::OBJECT_COLLIDER_SAMPLE> samples;
	m_pWorldObjectPreview->Collect_ObjectColliderSamples(samples);
	Draw_WorldObjectColliderSamples(samples);
#endif
}

// false 값을 m_bCompositionWorldPreviewBorrowsGateObjects에 기록한다.
void CLevel_KoukuSaydonArena::Debug_StopGateObjects()
{
	Debug_CancelGateObjects();
	m_pServerRaidCinematicBorrowedGateObjects = nullptr;
	m_bCompositionWorldPreviewBorrowsGateObjects = false;
	string status;

	if (m_pGateObjects && !Debug_ReleaseGateObjectPresentation(*m_pGateObjects, status))
	{
		OutputDebugStringA(("[KoukuGateObjects] " + status + "\n").c_str());
		return;
	}

	m_pWorldObjectPreviewBorrowedGateObjects = nullptr;
	m_pGateObjects.reset();
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_EncounterSequences(Level_KoukuSaydonArena.cpp)
// 입력 delta와 targets를 m_pGateObjects->player->Update에 전달한다. m_pGateObjects->player에 Update를 호출해 현재 프레임의 갱신을 맡긴다. 입력에는 delta, targets를 사용한다.
void CLevel_KoukuSaydonArena::Debug_UpdateGateObjects(const f32_t delta)
{
	// 판단 1. 지정한 관문의 활성 객체만 갱신한다. 재생해야 할 시퀀스가 끝났는지 확인해 다른 관문이나 일시중지 상태를
	// 현재 프레임으로 진행시키지 않는다.
	if (!m_pGateObjects || m_pGateObjects->suspended || m_pGateObjects->gateIndex != 2u)
	{
		return;
	}

	auto targets = Make_WorldSequenceTargets();
	targets.objectPreparationOwner = m_pGateObjects->player.get();
	m_pGateObjects->player->Update(delta, targets);

	for (const auto& [id, clock] : m_pGateObjects->instances)
	{
		if (!m_pGateObjects->player->Is_Playing(id))
		{
			m_strDebugGateStatus = "Gate 3 outer fire playback failed: " + m_pGateObjects->player->Get_Status();
			Debug_StopGateObjects();
			return;
		}
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Begin_ServerRaidCinematicPresentation
// 지원하는 관문 오브젝트인지 확인해 정지·재개 요청을 반영하고 현재 관문 표현을 갱신한다.
bool_t CLevel_KoukuSaydonArena::Debug_SetGateObjectsSuspended(const bool_t suspended, string& status)
{
	if (!m_pGateObjects || m_pGateObjects->gateIndex != 0u)
	{
		return true;
	}

	return suspended ? Debug_ReleaseGateObjectPresentation(*m_pGateObjects, status)
					 : Debug_StartGateObjectPresentation(*m_pGateObjects, status);
}
NS_END
