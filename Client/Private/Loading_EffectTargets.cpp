#include "Level_Loading.h"
#include "Loading_CharacterEffectCue.h"
#include "ActorCatalog.h"
#include "CharacterCatalog.h"
#include "CharacterSelectionState.h"
#include "WorldSequencePlayer.h"
#include "CharacterSelectWindowView.h"
#include "ClassSelectionPresentation.h"
#include "CharacterSpec.h"
#include "ClickMoveEffect.h"
#include "Loading_EffectCatalog.h"
#include "EffectFailureDiagnostic.h"
#include "Loading_EffectJob.h"
#include "Effect_Presentation.h"
#include "GameInstance.h"
#include "LevelRegistry.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Loader.h"
#include "Loading_MapCatalog.h"
#include "MapEffectDocument.h"
#include "NetworkManager.h"
#include "NpcActionEffectCueDocument.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternEffectCueDocument.h"
#include "ValtanPatternTree.h"

NS_BEGIN(Client)

// 로딩 화면에서 목적지별 이펙트를 수집한다. 메인 스레드만 대상 목록과 등록 상태를 바꾼다.
bool_t CLevel_Loading::Advance_TargetEffectPreparation(const bool_t bLoaderFinished)
{
	const bool_t bCharacterSelect = LEVEL::CHARACTER_SELECT == m_eNextLevelID;
	const bool_t bBern = LEVEL::BERN == m_eNextLevelID;
	const bool_t bValtanArena = LEVEL::VALTAN_ARENA == m_eNextLevelID;
	const bool_t bKoukuArena = LEVEL::KOUKUSAYDON_ARENA == m_eNextLevelID;

	if (!CClickMoveEffect::Uses_LevelMarkers(m_eNextLevelID))
	{
		return true;
	}

	if (!CEffectPresentationService::Drain_RuntimePreparationForLoading())
	{
		m_strEffectPreparationStatus = "Waiting for previous Effect worker cleanup.";
		return false;
	}

	const std::string TargetLabel =
		bCharacterSelect
			? "CHARACTER SELECT"
			: (bBern ? "BERN"
					 : (bValtanArena ? "VALTAN ARENA" : (bKoukuArena ? "KOUKUSAYDON ARENA" : "PLAYABLE LEVEL")));

	std::vector<std::string> sourceCinematicEffects;

	// 판단 1. 연출 메타데이터가 아직 로드 중이면 다음 프레임에 대상 ID를 다시 수집한다. 빈 목록을 확정해 준비가 끝난 것으로 표시하지 않는다.
	if (bValtanArena && !m_isEffectPreparationRegistered &&
		!CWorldSequencePlayer::Try_CollectPreparedAreaV1EffectTargets(
			ETOUI(LEVEL::VALTAN_ARENA),
			"LV_LUT_HEARTRB_ED",
			sourceCinematicEffects))
	{
		m_strEffectPreparationStatus = "Waiting for Valtan source cinematic metadata.";
		return false;
	}

	// 마하라카 워터팡 공격 시퀀스의 큰 이펙트 문서도 같은 로더 작업에서 준비한다.
	if (LEVEL::MAHARAKA == m_eNextLevelID && !m_isEffectPreparationRegistered &&
		!CWorldSequencePlayer::Try_CollectPreparedAreaV1EffectTargets(
			ETOUI(LEVEL::MAHARAKA),
			"LV_OCN_EVENTIS_MHP",
			sourceCinematicEffects))
	{
		m_strEffectPreparationStatus = "Waiting for Maharaka world sequence metadata.";
		return false;
	}

	if (LEVEL::MAHARAKA == m_eNextLevelID && !m_isEffectPreparationRegistered)
	{
		for (const char* suffix :
			 {"q.flight", "q.hit", "q.start", "w.flight", "w.hit", "r.flight", "r.hit", "shot.start", "e.speed"})
		{
			sourceCinematicEffects.push_back(std::string("effect.maharaka.watergun.") + suffix);
		}

		for (unsigned attack = 1u; attack <= 4u; ++attack)
		{
			sourceCinematicEffects.push_back(
				"effect.maharaka.watergun.watergun_att_" + std::to_string(attack) + ".full.restore");
		}
	}

	if (!m_isEffectPreparationRegistered)
	{
		std::string Status;

		// 선택 월드 마커 등록은 소유 스레드에서 대상 정보만 채운다.
		// CPU 리소스 준비는 같은 로더 작업에 합류하고 각 마커의 실패를 따로 기록한다.
		// 장식 마커는 실제 클릭 전에 준비 결과를 확정한다.
		m_EffectPreparationTargets = CClickMoveEffect::Queue_LevelResources(m_eNextLevelID);

		if (bCharacterSelect && CClassSelectionPresentation::Is_Configured())
		{
			std::vector<std::string> selectionEffects, selectionTargets;

			// 판단 2. 선택 장면 데이터가 누락되면 해당 미리보기만 제외한다.
			// 승인된 리소스는 이 Loading의 이펙트 준비 작업에 등록한다.
			if (CClassSelectionPresentation::Load_EffectTargets(
					"LV_LOBBY_CLASSSELECT_SL00",
					selectionEffects,
					Status) &&
				CEffectPresentationService::Queue_ProductTargets_Priority(selectionEffects, selectionTargets, Status))
			{
				m_EffectPreparationTargets.insert(
					m_EffectPreparationTargets.end(),
					selectionTargets.begin(),
					selectionTargets.end());
			}
			else
			{
				OutputDebugStringA(("[Level_Loading][ClassSelection] " + Status + "\n").c_str());
			}
		}

		if (bCharacterSelect || bBern || bValtanArena || bKoukuArena)
		{
			using LostArk::Shared::CHARACTER_CLASS_ID;
			const CHARACTER_CLASS_ID SelectedClass = CNetworkManager::Get().Get_LocalCharacterClass();

			if (!LostArk::Shared::Is_Supported_Playable_Character_Class(SelectedClass))
			{
				return Isolate_EffectPreparationFailure(
					TargetLabel,
					"Server admission has no supported Effect preparation class.");
			}

			const std::array<CHARACTER_CLASS_ID, 1> selectedClass = {SelectedClass};
			std::span<const CHARACTER_CLASS_ID> preparationClasses = selectedClass;
#ifndef _DEBUG
			if (bCharacterSelect)
			{
				preparationClasses = CCharacterCatalog::CHARACTER_SELECT_CLASSES;
			}
#endif
			for (const auto characterClass : preparationClasses)
			{
				const CHARACTER_SPEC* pSpec = CCharacterCatalog::Find_Spec(characterClass);

				if (nullptr == pSpec || nullptr == pSpec->pAssetName)
				{
					return Isolate_EffectPreparationFailure(TargetLabel, "playable class has no animation asset spec.");
				}

				ANIMATION_EFFECT_CUE_DOCUMENT PlayerCueDocument;
				std::vector<std::string> PlayerEffectAssetIds;

				if (!CAnimationEffectCueDocument::Load_ForProductPrewarm(
						pSpec->pAssetName,
						PlayerCueDocument,
						Status) ||
					!CEffectPresentationService::Queue_ProductCues_Priority(
						PlayerCueDocument.Cues,
						PlayerEffectAssetIds,
						Status))
				{
					// 판단 3. 직업의 선택 액션 자료가 손상되면 해당 표현의 실패만 분리한다.
					// 뒤에 오는 다른 로스터 직업은 자기 액션 준비를 계속한다.
					if (preparationClasses.size() == 1u)
					{
						return Isolate_EffectPreparationFailure(TargetLabel, Status);
					}

					OutputDebugStringA(
						("[Level_Loading][ClassEffects] " + std::string(pSpec->pAssetName) + ": " + Status + "\n")
							.c_str());
					continue;
				}

				m_EffectPreparationTargets.insert(
					m_EffectPreparationTargets.end(),
					PlayerEffectAssetIds.begin(),
					PlayerEffectAssetIds.end());
			}

			// 이 아레나에서 소환 가능한 에스더는 로더의 소환 목록을 기준으로 액션 이펙트를 함께 준비한다.
			if (bCharacterSelect || bValtanArena || bKoukuArena)
			{
				std::vector<std::string> EstherEffectAssetIds;

				for (const char* pEstherArchetypeId : {"NPC_59030", "NPC_58700", "NPC_59060", "NPC_59620", "NPC_59504"})
				{
					if (!CNpcActionEffectCueDocument::Load(pEstherArchetypeId, Status))
					{
						return Isolate_EffectPreparationFailure(TargetLabel, Status);
					}

					for (const NPC_ACTION_EFFECT_CUE& Cue : CNpcActionEffectCueDocument::Get_Cues(pEstherArchetypeId))
					{
						EstherEffectAssetIds.push_back(Cue.strEffectAssetId);
					}
				}

				std::sort(EstherEffectAssetIds.begin(), EstherEffectAssetIds.end());
				EstherEffectAssetIds.erase(
					std::unique(EstherEffectAssetIds.begin(), EstherEffectAssetIds.end()),
					EstherEffectAssetIds.end());

				if (!EstherEffectAssetIds.empty())
				{
					std::vector<std::string> EstherTargets;

					if (!CEffectPresentationService::Queue_ProductTargets_Priority(
							EstherEffectAssetIds,
							EstherTargets,
							Status))
					{
						return Isolate_EffectPreparationFailure(TargetLabel, Status);
					}

					m_EffectPreparationTargets.insert(
						m_EffectPreparationTargets.end(),
						EstherTargets.begin(),
						EstherTargets.end());
				}
			}

			// 직업 선택 아레나에서는 발탄을 요청할 때 생성할 수 있어 그때 필요한 환경 표현을 별도로 다룬다.
			if (bCharacterSelect || bValtanArena)
			{
				std::vector<std::string> defaultEffects{
					"effect.valtan.action.420627.stage000.full.restore",
					"effect.valtan.action.420628.stage000.full.restore"};

				// 판단 4. 캐릭터 선택과 발탄 전투에서 쓸 기본 파티클은 발탄의 보스 정의에서 가져온다. 다른 보스의 대상을 이 레벨의 필수 목록에 섞지 않는다.
				for (const auto& boss : CActorCatalog::Get_Bosses())
				{
					if (boss.clientPresentationId == "boss.valtan.client.v1")
					{
						// 판단 4-1. 보스 정의가 참조하는 각 파티클의 자산 ID를 모아 준비 큐에 넘긴다.
						for (const auto& particle : boss.defaultParticles)
						{
							defaultEffects.push_back(particle.effectAssetId);
						}
					}
				}

				if (!defaultEffects.empty())
				{
					std::vector<std::string> preparedTargets;

					if (!CEffectPresentationService::Queue_ProductTargets_Priority(
							defaultEffects,
							preparedTargets,
							Status))
					{
						return Isolate_EffectPreparationFailure(TargetLabel, Status);
					}

					m_EffectPreparationTargets.insert(
						m_EffectPreparationTargets.end(),
						preparedTargets.begin(),
						preparedTargets.end());
				}
			}

			if (bValtanArena)
			{
				CValtanCanonicalProductReadAdmission ProductAdmission;
				VALTAN_CANONICAL_READ_DIAGNOSTIC ProductDiagnostic;

				if (!ProductAdmission.Acquire(ProductDiagnostic))
				{
					return Isolate_EffectPreparationFailure(TargetLabel, ProductDiagnostic.strStatus);
				}

				VALTAN_PATTERN_EFFECT_CUE_DOCUMENT CueDocument;

				if (!CValtanPatternEffectCueDocument::Load_ForProductPrewarm(CueDocument, Status) ||
					CueDocument.Cues.empty())
				{
					return Isolate_EffectPreparationFailure(TargetLabel, Status);
				}

				const BOSS_ACTOR_ENTRY* pBossActor = CActorCatalog::Find_Boss(CueDocument.strOwnerArchetypeId);

				if (nullptr == pBossActor || pBossActor->combatObjectVisuals.empty())
				{
					return Isolate_EffectPreparationFailure(
						TargetLabel,
						nullptr == pBossActor ? CActorCatalog::Get_Status()
											  : "Valtan BossCatalog has no combat-object visuals to prepare.");
				}

				std::vector<std::string> EffectAssetIds;
				EffectAssetIds.insert(
					EffectAssetIds.end(),
					sourceCinematicEffects.begin(),
					sourceCinematicEffects.end());
				EffectAssetIds.reserve(CueDocument.Cues.size() + pBossActor->combatObjectVisuals.size());
#ifdef _DEBUG
				std::vector<std::string> OptionalV1EffectAssetIds;
				OptionalV1EffectAssetIds.reserve(CueDocument.Cues.size());
#endif
				for (const VALTAN_PATTERN_EFFECT_CUE& Cue : CueDocument.Cues)
				{
					EffectAssetIds.push_back(Cue.strEffectAssetId);
#ifdef _DEBUG
					if (!Cue.strV1EffectAssetId.empty())
					{
						OptionalV1EffectAssetIds.push_back(Cue.strV1EffectAssetId);
					}
#endif
				}

				for (const BOSS_COMBAT_OBJECT_VISUAL_ENTRY& Visual : pBossActor->combatObjectVisuals)
				{
					if (BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 == Visual.activeEffectKind)
					{
						EffectAssetIds.push_back(Visual.effectAssetId);
					}

					if (!Visual.hitEffectAssetId.empty())
					{
						EffectAssetIds.push_back(Visual.hitEffectAssetId);
					}

					if (!Visual.armedEffectAssetId.empty())
					{
						EffectAssetIds.push_back(Visual.armedEffectAssetId);
					}
				}

				if (!ProductAdmission.Validate_StillCurrent(Status))
				{
					return Isolate_EffectPreparationFailure(TargetLabel, Status);
				}
#ifdef _DEBUG
				// 판단 5. 선택적인 V1 시연 대상은 필수 V0보다 먼저 등록해 독립적인 준비 결과를 얻는다.
				if (!OptionalV1EffectAssetIds.empty())
				{
					std::vector<std::string> IgnoredV1Targets;
					std::string V1Status;

					if (!CEffectPresentationService::Queue_ProductTargets_Priority(
							OptionalV1EffectAssetIds,
							IgnoredV1Targets,
							V1Status))
					{
						OutputDebugStringA(
							("[Level_Loading] Optional Valtan Material V1 prewarm registration isolated: " + V1Status +
							 "\n")
								.c_str());
					}
				}
#endif
				std::vector<std::string> BossEffectAssetIds;

				if (!CEffectPresentationService::Queue_ProductTargets_Priority(
						EffectAssetIds,
						BossEffectAssetIds,
						Status) ||
					BossEffectAssetIds.empty())
				{
					return Isolate_EffectPreparationFailure(TargetLabel, Status);
				}

				m_EffectPreparationTargets.insert(
					m_EffectPreparationTargets.end(),
					BossEffectAssetIds.begin(),
					BossEffectAssetIds.end());
				std::sort(m_EffectPreparationTargets.begin(), m_EffectPreparationTargets.end());
				m_EffectPreparationTargets.erase(
					std::unique(m_EffectPreparationTargets.begin(), m_EffectPreparationTargets.end()),
					m_EffectPreparationTargets.end());
			}

			if (bKoukuArena)
			{
				if (!CActorCatalog::Initialize())
				{
					return Isolate_EffectPreparationFailure(TargetLabel, CActorCatalog::Get_Status());
				}

				std::vector<std::string> EffectAssetIds;
#ifndef _DEBUG
				// 판단 6. Release에서는 게시된 레이드가 참조하는 리소스를 입장 전에 모두 준비한다.
				// Debug에서는 기존 요청 시점의 준비·소비 경로를 유지한다.
				// 패턴 하나를 편집할 때 관계없는 패턴과 연출의 준비를 시작하지 않는다.
				if (!CKoukuSaydonPresentationPlayer::Collect_ProductEffectTargets(
						EffectAssetIds,
						m_KoukuV2EffectTargets,
						Status))
				{
					return Isolate_EffectPreparationFailure(TargetLabel, Status);
				}
#endif
				// 몬스터 클립 종료 큐도 준비된 V1 대상 캐시를 사용한다.
				for (const auto& monster : CActorCatalog::Get_Monsters())
				{
					for (const auto& attack : monster.attackPresentations)
					{
						if (!attack.endEffectAssetId.empty())
						{
							EffectAssetIds.push_back(attack.endEffectAssetId);
						}
					}
				}

				// 애니메이션 이펙트 큐가 없는 서버 전투 객체의 주기 효과는 카탈로그에서 표현 대상을 따로 확보한다.
				for (const BOSS_ACTOR_ENTRY& Boss : CActorCatalog::Get_Bosses())
				{
					if (!Boss.archetypeId.starts_with("BOSS_KOUKUSAYDON_") ||
						!Boss.clientPresentationId.starts_with("boss.koukusaydon.") ||
						!Boss.clientPresentationId.ends_with(".client.v1"))
					{
						continue;
					}

					for (const BOSS_COMBAT_OBJECT_VISUAL_ENTRY& Visual : Boss.combatObjectVisuals)
					{
						if (BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 == Visual.activeEffectKind)
						{
							EffectAssetIds.push_back(Visual.effectAssetId);
						}

						if (!Visual.hitEffectAssetId.empty())
						{
							EffectAssetIds.push_back(Visual.hitEffectAssetId);
						}

						if (!Visual.armedEffectAssetId.empty())
						{
							EffectAssetIds.push_back(Visual.armedEffectAssetId);
						}
					}
				}

				std::sort(EffectAssetIds.begin(), EffectAssetIds.end());
				EffectAssetIds.erase(std::unique(EffectAssetIds.begin(), EffectAssetIds.end()), EffectAssetIds.end());

				if (!EffectAssetIds.empty())
				{
					std::vector<std::string> BossEffectAssetIds;

					if (!CEffectPresentationService::Queue_ProductTargets_Priority(
							EffectAssetIds,
							BossEffectAssetIds,
							Status))
					{
						return Isolate_EffectPreparationFailure(TargetLabel, Status);
					}

					m_EffectPreparationTargets.insert(
						m_EffectPreparationTargets.end(),
						BossEffectAssetIds.begin(),
						BossEffectAssetIds.end());
				}

				std::sort(m_EffectPreparationTargets.begin(), m_EffectPreparationTargets.end());
				m_EffectPreparationTargets.erase(
					std::unique(m_EffectPreparationTargets.begin(), m_EffectPreparationTargets.end()),
					m_EffectPreparationTargets.end());
			}
		}

		if (LEVEL::MAHARAKA == m_eNextLevelID && !sourceCinematicEffects.empty())
		{
			std::vector<std::string> preparedSequenceEffects;

			if (!CEffectPresentationService::Queue_ProductTargets_Priority(
					sourceCinematicEffects,
					preparedSequenceEffects,
					Status))
			{
				return Isolate_EffectPreparationFailure(TargetLabel, Status);
			}

			m_EffectPreparationTargets.insert(
				m_EffectPreparationTargets.end(),
				preparedSequenceEffects.begin(),
				preparedSequenceEffects.end());
		}

		if (bCharacterSelect || bBern || bValtanArena || bKoukuArena)
		{
			const std::vector<std::string> battleItems{
				"effect.world.item.destruction_bomb",
				"effect.world.item.destruction_bomb.flight",
				"effect.world.item.whirlwind_grenade",
				"effect.world.item.whirlwind_grenade.flight",
				"effect.world.item.holy_charm",
				"effect.world.item.time_stop"};
			std::vector<std::string> prepared;

			if (!CEffectPresentationService::Queue_ProductTargets_Priority(battleItems, prepared, Status))
			{
				return Isolate_EffectPreparationFailure(TargetLabel, Status);
			}

			m_EffectPreparationTargets.insert(m_EffectPreparationTargets.end(), prepared.begin(), prepared.end());
		}

		// 게시된 지역의 월드 이펙트를 기존 로더에서 준비해 레벨이 같은 리소스를 재생한다.
		const CLIENT_LEVEL_DESCRIPTOR* mapLevel = CLevelRegistry::Find(m_eNextLevelID);

		if (nullptr != mapLevel && nullptr != mapLevel->pMapAreaId)
		{
			const std::filesystem::path mapEffectsPath =
				CMapAssetCatalog::Get_MapDataRoot() / (std::string(mapLevel->pMapAreaId) + ".mapeffects.json");
			std::error_code mapEffectsError;
			auto binary = mapEffectsPath;
			binary += L".lbin";

			const bool mapEffectsExist = std::filesystem::exists(binary, mapEffectsError);

			if (mapEffectsError)
			{
				return Isolate_EffectPreparationFailure(
					TargetLabel,
					"Area Map Effect path could not be inspected: " + mapEffectsError.message());
			}

			if (bValtanArena || mapEffectsExist)
			{
				CMapEffectDocument mapEffects;

				if (!mapEffects.Load_Product(mapEffectsPath, mapLevel->pMapAreaId, Status))
				{
					return Isolate_EffectPreparationFailure(TargetLabel, Status);
				}

				std::vector<std::string> mapEffectIds;

				for (const auto& world : mapEffects.Get_WorldEffects())
				{
					mapEffectIds.push_back(world.effectAssetId);
				}

				if (!mapEffectIds.empty())
				{
					std::vector<std::string> preparedMapEffects;

					if (!CEffectPresentationService::Queue_ProductTargets_Priority(
							mapEffectIds,
							preparedMapEffects,
							Status))
					{
						return Isolate_EffectPreparationFailure(TargetLabel, Status);
					}

					m_EffectPreparationTargets.insert(
						m_EffectPreparationTargets.end(),
						preparedMapEffects.begin(),
						preparedMapEffects.end());
				}
			}
		}

		std::sort(m_EffectPreparationTargets.begin(), m_EffectPreparationTargets.end());
		m_EffectPreparationTargets.erase(
			std::unique(m_EffectPreparationTargets.begin(), m_EffectPreparationTargets.end()),
			m_EffectPreparationTargets.end());
		m_isEffectPreparationRegistered = true;
		m_iEffectPreparationTargetCount = static_cast<uint32_t>(m_EffectPreparationTargets.size());
		m_strEffectPreparationStatus = TargetLabel + ": queued " + std::to_string(m_iEffectPreparationTargetCount) +
									   " Product Effects for the target presentation.";
	}

	// 판단 7. 레벨은 프레임마다 준비 상태를 조회한다. 대상 목록은 이 세대에서 한 번만 작업자에게 넘겨 앞서 준비한 문서의 반영을 다시 시작하지 않게 한다.
	if (!m_isEffectLoadJobStarted)
	{
		std::string JobStatus;

		if (!CEffectPresentationService::Begin_LoadingProductCuePreparation(
				m_pLoader->Get_EffectLoadJob(),
				m_iEffectLoadJobEpoch,
				m_EffectPreparationTargets,
				JobStatus))
		{
			return Isolate_EffectPreparationFailure(
				TargetLabel,
				"Loader-worker Effect staging could not start: " + JobStatus);
		}

		m_isEffectLoadJobStarted = true;

		if (bKoukuArena)
		{
			m_iKoukuV1StartedMs = GetTickCount64();
		}

		m_strEffectPreparationStatus = JobStatus;
	}

	const EFFECT_PRODUCT_PREWARM_TARGET_PROBE Probe =
		CEffectPresentationService::Get_ProductCuePreparationProbe(m_EffectPreparationTargets);

	m_iEffectPreparationTargetCount = Probe.iTargetCount;
	m_iEffectPreparationPreparedCount = Probe.iPreparedCount;
	m_iEffectPreparationFailedCount =
		Probe.iFailedCount + Probe.iUnavailableCount + (m_strEffectPreparationRegistrationFailure.empty() ? 0u : 1u);

	const bool_t bActivationReady =
		Is_ProductPrewarmTargetActivationReady(Probe, !m_strEffectPreparationRegistrationFailure.empty());

	// 판단 8. 선택된 대상들이 현재 버전에서 확정되기 전에는 레벨을 활성화하지 않는다. 해당 대상의 대기 수와 백그라운드 큐 전체의 대기 수를 분리해 진행 문구에 남긴다.
	if (!bActivationReady)
	{
		if (!m_strEffectPreparationRegistrationFailure.empty())
		{
			m_strEffectPreparationStatus = TargetLabel + ": Effect preparation isolated; waiting for "
														 "the current Product Effect catalog revision.";
		}
		else
		{
			m_strEffectPreparationStatus =
				TargetLabel + ": preparing Product Effects " +
				std::to_string(m_iEffectPreparationPreparedCount + m_iEffectPreparationFailedCount) + "/" +
				std::to_string(m_iEffectPreparationTargetCount) + " (selected pending " +
				std::to_string(Probe.iPendingCount) + ", background pending " +
				std::to_string(Probe.iQueuePendingCount) + ").";
		}

		return false;
	}

	if (bKoukuArena)
	{
		if (!m_isKoukuV1TimingRecorded)
		{
			m_isKoukuV1TimingRecorded = true;
			Write_EffectFailureDiagnostic(
				"Kouku.Loading.V1Settled",
				"elapsed_ms=" + std::to_string(GetTickCount64() - m_iKoukuV1StartedMs) +
					" targets=" + std::to_string(m_iEffectPreparationTargetCount) +
					" prepared=" + std::to_string(m_iEffectPreparationPreparedCount) +
					" failed=" + std::to_string(m_iEffectPreparationFailedCount));
		}

		// 판단 8-1. 쿠크 레이드의 필수 대상에서 실패하면 원인과 자산 ID를 찾고 활성화를 보류한다. 이 값은 로딩 레벨이 실패 복구를 시작할 때 사용한다.
		if (m_iEffectPreparationFailedCount != 0u)
		{
			m_strEffectPreparationStatus =
				"Required raid Effect preparation failed: " + m_strEffectPreparationRegistrationFailure;

			for (const auto& id : m_EffectPreparationTargets)
			{
				const auto failure = CEffectPresentationService::Get_ProductCuePreparationFailure(id);

				if (!failure.empty())
				{
					m_strEffectPreparationStatus += id + ": " + failure;
					break;
				}
			}

			return false;
		}

		if (!bLoaderFinished)
		{
			return false;
		}

		if (!m_isKoukuV2Prepared)
		{
#ifndef _DEBUG
			if (!CKoukuSaydonPresentationPlayer::Prewarm_ProductEffectResources(
					m_pDevice,
					m_pContext,
					m_KoukuV2EffectTargets,
					m_strEffectPreparationStatus))
			{
				m_strEffectPreparationRegistrationFailure = m_strEffectPreparationStatus;
				m_iEffectPreparationFailedCount = 1u;
				return false;
			}
#endif
			// Debug에서 V2는 실제 첫 사용자가 준비한다.
			m_isKoukuV2Prepared = true;
		}
	}

	if (!m_strEffectPreparationRegistrationFailure.empty())
	{
		m_strEffectPreparationStatus = TargetLabel +
									   ": Effect preparation isolated: " + m_strEffectPreparationRegistrationFailure +
									   " Continuing without blocking on unrelated Effect work.";
	}
	else if (0u != m_iEffectPreparationFailedCount)
	{
		m_strEffectPreparationStatus = TargetLabel + ": Product Effect preparation settled with " +
									   std::to_string(m_iEffectPreparationFailedCount) +
									   " isolated failure(s); continuing.";
	}
	else
	{
		m_strEffectPreparationStatus = TargetLabel + ": prepared " + std::to_string(m_iEffectPreparationPreparedCount) +
									   " Product Effects for the target presentation.";
	}

	return true;
}

bool_t CLevel_Loading::Isolate_EffectPreparationFailure(const string& TargetLabel, const string& Status)
{
	m_isEffectPreparationRegistered = true;
	m_EffectPreparationTargets.clear();
	m_iEffectPreparationTargetCount = 0u;
	m_iEffectPreparationPreparedCount = 0u;
	m_iEffectPreparationFailedCount = 1u;
	m_strEffectPreparationRegistrationFailure = Status;
	m_strEffectPreparationStatus = TargetLabel + ": Effect preparation isolated: " + Status;

	if (!m_isEffectLoadJobStarted && nullptr != m_pLoader)
	{
		std::string JobStatus;

		if (CEffectPresentationService::Begin_LoadingProductCuePreparation(
				m_pLoader->Get_EffectLoadJob(),
				m_iEffectLoadJobEpoch,
				{},
				JobStatus))
		{
			m_isEffectLoadJobStarted = true;
		}
		else
		{
			CEffectPresentationService::Cancel_LoadingProductCuePreparation(
				m_pLoader->Get_EffectLoadJob(),
				m_iEffectLoadJobEpoch);
		}
	}

	OutputDebugStringA(("[Level_Loading] " + m_strEffectPreparationStatus + "\n").c_str());

	return false;
}

NS_END
