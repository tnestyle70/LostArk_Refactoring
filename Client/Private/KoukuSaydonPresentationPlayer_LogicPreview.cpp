// 로컬 쿠크 미리보기에서 Logic의 공중 이동·추적·투사체 연출을 계산하고 필요한 이펙트와 임시 상태를 관리한다.

#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "KoukuPresentationLogicPreview.h"
#include "KoukuSaydonCompositionDocument.h"
#include "ActorCatalog.h"
#include "Character.h"
#include "EffectV2_Runtime.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/WorldCollisionContract.h"

using namespace Client::KoukuLogicPreview;

using namespace LostArk::Shared;

using namespace DirectX;

NS_BEGIN(Client::KoukuLogicPreview)
// 대표 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview
// document.Logics에서 strLogicId 값이 occurrence와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const LOGIC* Find_BlueCircleLogic(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence)
{
	if (!occurrence.bEnabled)
	{
		return nullptr;
	}

	const auto found = std::find_if(
		document.Logics.begin(),
		document.Logics.end(),
		[&](const auto& logic)
		{
			return logic.strLogicId == occurrence.strLogicId;
		});

	return found != document.Logics.end() && found->strLogicType == "TRIGGER" &&
				   found->strTriggerKind == "ALBION_BLUE_CIRCLE"
			   ? &*found
			   : nullptr;
}

// 대표 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview
// document.Logics에서 strLogicId 값이 occurrence와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const LOGIC* Find_SelectedAirborneLogic(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence)
{
	if (!occurrence.bEnabled)
	{
		return nullptr;
	}

	const auto found = std::find_if(
		document.Logics.begin(),
		document.Logics.end(),
		[&](const auto& logic)
		{
			return logic.strLogicId == occurrence.strLogicId;
		});

	return found != document.Logics.end() && found->strLogicType == "TRIGGER" &&
				   found->strTriggerKind == "ALBION_AIRBORNE" && found->Airborne.strAirbornePhase == "SELECT_PLAYER" &&
				   found->Airborne.strAirborneTargetPositionPolicy == "SELECT" &&
				   !found->SelectedFlight.strSelectedEffectGroupId.empty()
			   ? &*found
			   : nullptr;
}

// 대표 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview
// 선택한 로직이 플레이어 중심 원형 표시를 지원하는지 판정한다.
bool Supports_PlayerCenteredCircle(const LOGIC& logic)
{
	return logic.PlayerEffects.iCountPerPlayer == 1u && logic.PlayerEffects.fPlayerEffectRadiusM == 0.0 &&
		   !logic.PlayerEffects.bRandomPlayerOnly && logic.PlayerEffects.iArenaRandomCount == 0u &&
		   logic.PlayerEffects.iEffectLifetimeMs > 0u && logic.PlayerEffects.iEffectLifetimeMs <= 600000u;
}

// 대표 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview
// CActorCatalog::Find_BossCombatObjectVisual에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* Find_BlueCircleVisual(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	return CActorCatalog::Find_BossCombatObjectVisual(
		CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(pattern.strTargetBossPlacementId),
		"combatobject.kouku.albion.bluecircle",
		"combatvisual.kouku.albion.bluecircle");
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview
// 유효한 네트워크 ID와 전투 준비·생존 상태를 가진 플레이어 중 마리오 등 제외 조건에 걸리지 않는 대상만 후보로 삼는다.
bool Is_EligiblePlayer(const KOUKU_CARD_PRESENTATION_VIEW& player)
{
	const auto& snapshot = player.Snapshot;

	return snapshot.iNetEntityId != INVALID_NET_ENTITY_ID && snapshot.isCombatReady && snapshot.iCurrentHp != 0u &&
		   snapshot.iMarioStage == 0u && snapshot.eAction != PLAYER_ACTION_STATE::DEAD &&
		   snapshot.eAction != PLAYER_ACTION_STATE::FALLING && std::isfinite(snapshot.fPositionX) &&
		   std::isfinite(snapshot.fPositionY) && std::isfinite(snapshot.fPositionZ);
}
NS_END

NS_BEGIN(Client)

// 대표 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview
// 선택한 공중 이동 대상의 위치·상태를 기반으로 해당 연출의 샘플 정보를 만든다.
bool CKoukuSaydonPresentationPlayer::Build_SelectedAirbornePresentation(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const LOGIC& logic,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence,
	PRODUCT_PATTERN& output,
	string& error)
{
	PRODUCT_PATTERN staged;
	staged.pattern.strPatternId = pattern.strPatternId + ".selected-effect";

	const auto first = std::find_if(
		pattern.PresentationOccurrences.begin(),
		pattern.PresentationOccurrences.end(),
		[&](const auto& row)
		{
			return row.strSelectionGroupId == logic.SelectedFlight.strSelectedEffectGroupId;
		});

	// 판단 1. pattern.PresentationOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (first == pattern.PresentationOccurrences.end())
	{
		error = "Selected airborne Effect group is absent: " + logic.SelectedFlight.strSelectedEffectGroupId;
		return false;
	}

	const auto origin = first->Transform.PositionOffset;
	set<string> resources;

	// 판단 2. staged.document.PresentationResources에 넣을 값은 pattern.PresentationOccurrences의 각 항목에서 가져온다.
	for (const auto& source : pattern.PresentationOccurrences)
	{
		// 판단 2-1. 이번 순회의 ID 기준은 logic이다. source.strSelectionGroupId 값이 다르면 이 항목을 건너뛴다.
		if (source.strSelectionGroupId != logic.SelectedFlight.strSelectedEffectGroupId)
		{
			continue;
		}

		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&](const auto& row)
			{
				return row.strResourceId == source.strResourceId;
			});
		const auto endMs = uint64_t(source.iStartMs) + source.iDurationMs;

		// 판단 2-2. document.PresentationResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (resource == document.PresentationResources.end() ||
			resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT || source.Anchor.strAnchorKind != "MAP" ||
			source.Anchor.bFollowBoss || !source.Anchor.strBone.empty() || !source.Anchor.strWorldId.empty() ||
			source.iStartMs < occurrence.iStartMs || endMs > 600000u)
		{
			error = "Selected airborne group needs finite MAP Effects after SELECT: " + source.strOccurrenceId;
			return false;
		}

		if (resources.insert(resource->strResourceId).second)
		{
			staged.document.PresentationResources.push_back(*resource);
		}

		auto row = source;
		row.iStartMs -= occurrence.iStartMs;

		for (size_t axis = 0u; axis < row.Transform.PositionOffset.size(); ++axis)
		{
			row.Transform.PositionOffset[axis] -= origin[axis];
		}

		row.Anchor.strAnchorKind = "BOSS";
		row.Anchor.bFollowBoss = logic.SelectedFlight.iSelectedFlightMs != 0u;
		row.strSelectionGroupId.clear();
		staged.durationMs = (std::max)(staged.durationMs, uint32_t(endMs - occurrence.iStartMs));
		staged.pattern.PresentationOccurrences.push_back(std::move(row));
	}

	if (staged.pattern.PresentationOccurrences.empty())
	{
		error = "Selected airborne Effect group requires a member.";
		return false;
	}

	staged.pattern.iDurationMs = staged.durationMs;
	output = std::move(staged);
	error.clear();

	return true;
}

// 현재 로직 박스에서 재생할 미리보기 이펙트들을 수집한다.
bool CKoukuSaydonPresentationPlayer::Collect_LogicPreviewEffects(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	set<string>& targets)
{
	// 판단 1. pattern.LogicOccurrences에서 id에 대응하는 항목을 찾기 위해 occurrence를 하나씩 대조한다.
	for (const auto& occurrence : pattern.LogicOccurrences)
	{
		if (const auto* selected = Find_SelectedAirborneLogic(document, occurrence))
		{
			PRODUCT_PATTERN group;

			if (!Build_SelectedAirbornePresentation(document, pattern, *selected, occurrence, group, m_strStatus))
			{
				return false;
			}

			for (const auto& resource : group.document.PresentationResources)
			{
				if (resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT")
				{
					targets.insert(resource.strAssetId);
				}
			}

			continue;
		}

		if (occurrence.bEnabled)
		{
			const auto pursuit = std::find_if(
				document.Logics.begin(),
				document.Logics.end(),
				[&](const auto& row)
				{
					return row.strLogicId == occurrence.strLogicId && Kouku_LogicHasPursuitPolicy(row);
				});

			// 판단 1-1. pursuit가 document.Logics의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (pursuit != document.Logics.end())
			{
				auto ids = pursuit->Pursuit.PursuitVisualIds;
				ids.push_back(pursuit->Pursuit.strContactVisualId);

				// 판단 1-1-1. ids에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
				for (const auto& id : ids)
				{
					const auto resource = std::find_if(
						document.PresentationResources.begin(),
						document.PresentationResources.end(),
						[&](const auto& row)
						{
							return row.strResourceId == id && row.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
						});

					// 판단 1-1-1-1. document.PresentationResources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
					if (resource == document.PresentationResources.end())
					{
						m_strStatus = "Pursuit preparation requires its saved Effect resource: " + id;
						return false;
					}

					targets.insert(resource->strAssetId);
				}

				continue;
			}
		}

		const auto* logic = Find_BlueCircleLogic(document, occurrence);

		if (!logic || !Supports_PlayerCenteredCircle(*logic))
		{
			continue;
		}

		const auto* visual = Find_BlueCircleVisual(pattern);

		// 판단 1-2. visual의 멤버 effectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!visual || visual->activeEffectKind != BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 ||
			visual->effectAssetId.empty())
		{
			m_strStatus = "Player-centered Albion preview has no supported BossCatalog Effect visual.";
			return false;
		}

		targets.insert(visual->effectAssetId);
	}

	return true;
}

// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
// 선택 로직을 현재 시각에서 샘플링해 대상·지오메트리·이펙트를 미리보기에 반영한다.
void CKoukuSaydonPresentationPlayer::Sample_LogicPreview(
	SESSION& owner,
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const float clockMs,
	const bool paused)
{
	if (!m_bPreviewPlaying || m_bModelReferencePreview || !std::isfinite(clockMs) || clockMs < 0.f)
	{
		return;
	}

	const bool previewOwner = &owner == &m_PreviewSession || std::any_of(
																 m_BundlePreviewMembers.begin(),
																 m_BundlePreviewMembers.end(),
																 [&](const auto& member)
																 {
																	 return &owner == &member.session;
																 });

	// Child Effect sessions re-enter Sample through the existing resource path.
	// They never own gameplay Logic or recursively create another volley.
	if (!previewOwner)
	{
		return;
	}

	for (const auto& occurrence : pattern.LogicOccurrences)
	{
		if (occurrence.bEnabled)
		{
			const auto pursuit = std::find_if(
				document.Logics.begin(),
				document.Logics.end(),
				[&](const auto& row)
				{
					return row.strLogicId == occurrence.strLogicId && Kouku_LogicHasPursuitPolicy(row);
				});

			if (pursuit != document.Logics.end())
			{
				Sample_PursuitPreview(owner, document, pattern, *pursuit, occurrence, clockMs, paused);
				continue;
			}
		}

		if (const auto* selected = Find_SelectedAirborneLogic(document, occurrence))
		{
			auto& trigger = m_LogicPreviewTriggers[owner.key][occurrence.strOccurrenceId];
			const double startMs = std::ceil(double(occurrence.iStartMs) * .03) * (1000.0 / 30.0);
			const double ageMs = double(clockMs) - startMs;

			if (ageMs < 0.0)
			{
				for (auto& spawn : trigger.spawns)
				{
					Stop_Session(spawn.session);
				}

				continue;
			}

			if (!trigger.captured)
			{
				const auto member = std::find_if(
					m_BundlePreviewMembers.begin(),
					m_BundlePreviewMembers.end(),
					[&](const auto& row)
					{
						return &row.session == &owner;
					});

				// 판단 1. m_BundlePreviewMembers의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (member == m_BundlePreviewMembers.end())
				{
					m_strStatus = "Selected airborne group requires the same actor preview selection owner.";
					continue;
				}

				const auto capture = member->airborneSelections.find(occurrence.strOccurrenceId);

				if (capture == member->airborneSelections.end())
				{
					m_strStatus = "Selected airborne group has no captured ground point.";
					continue;
				}

				PRODUCT_PATTERN presentation;

				// 판단 2. Sample_BundlePreviewPose도 occurrence를 사용하므로 먼저 Build_SelectedAirbornePresentation의 결과를
				// 확인한다. 이 항목은 건너뛴다.
				if (!Build_SelectedAirbornePresentation(
						document,
						pattern,
						*selected,
						occurrence,
						presentation,
						m_strStatus))
				{
					continue;
				}

				LOGIC_PREVIEW_SPAWN spawn;
				spawn.session.key = owner.key + ":selected:" + occurrence.strOccurrenceId;

				const auto& position = capture->second.second;
				DirectX::XMStoreFloat4x4(
					&spawn.pivot,
					DirectX::XMMatrixTranslation(position.x, position.y, position.z));

				if (selected->SelectedFlight.iSelectedFlightMs)
				{
					float3_t source;
					float yaw = 0.f;

					if (!Sample_BundlePreviewPose(*member, occurrence.iStartMs, source, yaw, false))
					{
						continue;
					}

					const float angle = DirectX::XMConvertToRadians(yaw);
					const auto& offset = selected->SelectedFlight.SelectedFlightSourceOffset;
					source.x += float(std::cos(angle) * offset[0] + std::sin(angle) * offset[2]);
					source.y += float(offset[1]);
					source.z += float(-std::sin(angle) * offset[0] + std::cos(angle) * offset[2]);

					const auto target = spawn.pivot;
					const auto flightMs = selected->SelectedFlight.iSelectedFlightMs;
					const auto arc = selected->SelectedFlight.fSelectedFlightArcHeightM;
					spawn.session.exactRootOverride =
						[source, target, flightMs, arc](float seconds, float4x4_t& out, string& error)
					{
						out = Sample_SelectedFlightPivot(source, target, seconds * 1000.0, flightMs, arc);
						error.clear();
						return true;
					};
				}

				trigger.presentation = std::move(presentation);
				trigger.spawns.push_back(std::move(spawn));
				trigger.captured = true;
			}

			for (auto& spawn : trigger.spawns)
			{
				if (ageMs >= trigger.presentation.durationMs)
				{
					Stop_Session(spawn.session);
				}
				else
				{
					auto pivot = spawn.pivot;

					if (spawn.session.exactRootOverride)
					{
						spawn.session.exactRootOverride(float(ageMs * .001), pivot, m_strStatus);
					}

					Sample(
						spawn.session,
						trigger.presentation.document,
						trigger.presentation.pattern,
						float(ageMs),
						paused,
						pivot,
						nullptr);
				}
			}

			continue;
		}

		const auto* logic = Find_BlueCircleLogic(document, occurrence);

		// 판단 3. logic의 멤버 PlayerEffects에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!logic || !Supports_PlayerCenteredCircle(*logic))
		{
			continue;
		}

		auto& trigger = m_LogicPreviewTriggers[owner.key][occurrence.strOccurrenceId];

		// Server mechanic cues begin on the first 30 Hz tick at/after their box.
		const double startMs = std::ceil(double(occurrence.iStartMs) * .03) * (1000.0 / 30.0);
		const double ageMs = double(clockMs) - startMs;

		if (ageMs < 0.0 || ageMs >= logic->PlayerEffects.iEffectLifetimeMs)
		{
			for (auto& spawn : trigger.spawns)
			{
				Stop_Session(spawn.session);
			}

			continue;
		}

		if (!trigger.captured)
		{
			const auto* visual = Find_BlueCircleVisual(pattern);

			if (!visual || visual->activeEffectKind != BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 ||
				visual->effectAssetId.empty())
			{
				m_strStatus = "Albion preview cannot resolve its BossCatalog Effect visual.";
				continue;
			}

			PRODUCT_PATTERN presentation;
			presentation.pattern.strPatternId = pattern.strPatternId + ".logic-preview";
			presentation.durationMs = logic->PlayerEffects.iEffectLifetimeMs;
			presentation.pattern.iDurationMs = presentation.durationMs;
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
			resource.strResourceId = "preview.albion.bluecircle";
			resource.strResourceKind = "V1_EFFECT";
			resource.strAssetId = visual->effectAssetId;
			resource.iDurationMs = presentation.durationMs;
			presentation.document.PresentationResources.push_back(resource);
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE effect;
			effect.strOccurrenceId = occurrence.strOccurrenceId + ".effect";
			effect.strResourceId = resource.strResourceId;
			effect.iDurationMs = presentation.durationMs;
			effect.Anchor.bFollowBoss = false;
			// Make_Pivot normalizes its anchor basis; retain the catalog's
			// authoritative visual scale on this private execution occurrence.
			effect.Transform.Scale = {visual->worldScale.x, visual->worldScale.y, visual->worldScale.z};
			presentation.pattern.PresentationOccurrences.push_back(effect);
			vector<LOGIC_PREVIEW_SPAWN> spawns;
			set<LostArk::Shared::NET_ENTITY_ID> seen;
			bool admitted = true;

			// 판단 4. spawns에 넣을 값은 m_LogicPreviewPlayers의 각 항목에서 가져온다.
			for (const auto& player : m_LogicPreviewPlayers)
			{
				// 판단 4-1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (!Is_EligiblePlayer(player) || !seen.insert(player.Snapshot.iNetEntityId).second)
				{
					continue;
				}

				const auto& snapshot = player.Snapshot;
				float3_t position{snapshot.fPositionX, snapshot.fPositionY, snapshot.fPositionZ};

				// 판단 4-2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (const auto character = player.pCharacter.lock())
				{
					float3_t ground;

					// 판단 4-2-1. ground.y가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
					if (!character->Try_SampleTargetGround(position.x, position.z, ground) || !std::isfinite(ground.y))
					{
						admitted = false;
						break;
					}

					position.y = ground.y;
				}

				LOGIC_PREVIEW_SPAWN spawn;
				spawn.session.key =
					owner.key + ":logic:" + occurrence.strOccurrenceId + ":" + std::to_string(snapshot.iNetEntityId);
				DirectX::XMStoreFloat4x4(
					&spawn.pivot,
					DirectX::XMMatrixTranslation(position.x, position.y, position.z));
				spawns.push_back(std::move(spawn));
			}

			// Empty rooms consume the one-shot trigger too. Never emit late
			// when a player becomes eligible after the authored boundary.
			trigger.captured = true;
			trigger.presentation = std::move(presentation);

			if (admitted)
			{
				trigger.spawns = std::move(spawns);
			}
			else
			{
				m_strStatus = "Albion preview preserved existing Effects: player ground is unavailable.";
			}
		}

		for (auto& spawn : trigger.spawns)
		{
			Sample(
				spawn.session,
				trigger.presentation.document,
				trigger.presentation.pattern,
				float(ageMs),
				paused,
				spawn.pivot,
				nullptr);
		}
	}
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_LogicPreview
void CKoukuSaydonPresentationPlayer::Sample_PursuitPreview(
	SESSION& owner,
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const LOGIC& logic,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence,
	const float clockMs,
	const bool paused)
{
	// 판단 1. 기존 ToolPreview의 Effect 세션과 30 Hz pose 기록을 함께 사용한다.
	// 비추적 카드도 표시하지만 전투 객체·명령·피해 판정은 생성하지 않는다.
	if (logic.Pursuit.PursuitVisualIds.empty() || logic.Pursuit.PursuitVisualIds.size() > 4u ||
		logic.Pursuit.iCountPerWave > 16u)
	{
		m_strStatus = "Pursuit Preview requires 1-4 saved visuals and 0 (all types) or 1-16 cards per wave.";
		return;
	}

	// 저작 UI의 0은 모든 무늬를 한 장씩 발사한다는 뜻이다. publisher가 저장 시
	// 생략한 count를 무늬 수로 정규화하듯 Preview도 발생 수·간격·방향에 같은 값을 쓴다.
	const uint32_t countPerWave = logic.Pursuit.iCountPerWave
									  ? logic.Pursuit.iCountPerWave
									  : static_cast<uint32_t>(logic.Pursuit.PursuitVisualIds.size());
	constexpr double tickMs = 1000.0 / 30.0;

	// 현재 P48은 28회 × 6장이다. 전체 발생 기록을 보존하되 메모리 상한은 유지한다.
	constexpr size_t maxProjectiles = 256u, maxPoses = 65536u;
	constexpr uint32_t maxTicks = 18000u;

	// Server cadence, GameRoom_BossSimulation.cpp:857 and :915: interval zero fires
	// one wave and never reschedules; otherwise a wave fires every interval while
	// the Duration window is open. Ticks_FromMs rounds up, as the room clock does.
	const auto ticksFromMs = [](const uint32_t ms)
	{
		return static_cast<uint32_t>((uint64_t(ms) * 30u + 999u) / 1000u);
	};
	const uint32_t intervalTicks =
		logic.Tracking.iSpawnIntervalMs ? (std::max)(1u, ticksFromMs(logic.Tracking.iSpawnIntervalMs)) : 0u;
	const uint32_t windowTicks =
		intervalTicks ? ticksFromMs(occurrence.iStartMs + occurrence.iDurationMs) - ticksFromMs(occurrence.iStartMs)
					  : 0u;
	const uint32_t waveCount = intervalTicks ? (std::max)(1u, (windowTicks + intervalTicks - 1u) / intervalTicks) : 1u;
	const double authoredStart = std::ceil(double(occurrence.iStartMs) / tickMs) * tickMs;
	auto& trigger = m_LogicPreviewTriggers[owner.key][occurrence.strOccurrenceId];
	const auto stop = [&]()
	{
		for (auto& projectile : trigger.projectiles)
		{
			Stop_Session(projectile.flight);
			Stop_Session(projectile.contact);
		}
	};

	if (double(clockMs) < authoredStart)
	{
		stop();
		return;
	}

	size_t projectileCount = 0u, poseCount = 0u;

	for (const auto& [key, triggers] : m_LogicPreviewTriggers)
	{
		for (const auto& [id, row] : triggers)
		{
			for (const auto& projectile : row.projectiles)
			{
				++projectileCount;
				poseCount += projectile.poses.size();
			}
		}
	}

	const auto eligible = [](const KOUKU_CARD_PRESENTATION_VIEW& player)
	{
		return Is_EligiblePlayer(player) && player.Snapshot.eAction != PLAYER_ACTION_STATE::GRABBED;
	};
	const auto findPlayer = [&](NET_ENTITY_ID id) -> const KOUKU_CARD_PRESENTATION_VIEW*
	{
		const auto found = std::find_if(
			m_LogicPreviewPlayers.begin(),
			m_LogicPreviewPlayers.end(),
			[&](const auto& player)
			{
				return player.Snapshot.iNetEntityId == id && eligible(player);
			});

		return found == m_LogicPreviewPlayers.end() ? nullptr : &*found;
	};

	if (!trigger.captured)
	{
		// 비추적은 입력 대상이 없어도 이미 끝난 발사 창의 유한 tail을 seek로 복원한다.
		// 추적의 관찰되지 않은 표적 선택 시점은 기존 정책대로 새로 만들지 않는다.
		if (logic.Pursuit.bPursuitHoming && logic.strLogicType != "TRIGGER" &&
			double(clockMs) >= authoredStart + occurrence.iDurationMs)
		{
			return;
		}

		const KOUKU_CARD_PRESENTATION_VIEW* selected = nullptr;

		for (const auto& player : m_LogicPreviewPlayers)
		{
			if (eligible(player) && (!selected || player.Snapshot.iNetEntityId < selected->Snapshot.iNetEntityId))
			{
				selected = &player;
			}
		}

		if (logic.Pursuit.bPursuitHoming && (!selected || (trigger.awaitingPlayer && paused)))
		{
			trigger.awaitingPlayer = true;
			m_strStatus =
				"Pursuit Preview has no eligible player at its observed birth; waiting for an eligible target.";
			return;
		}

		const size_t plannedProjectiles = size_t(waveCount) * countPerWave;

		if (projectileCount + plannedProjectiles > maxProjectiles || poseCount + plannedProjectiles > maxPoses)
		{
			m_strStatus = "Pursuit Preview reached its 256-projectile/65536-pose bound.";
			return;
		}

		const auto makePresentation =
			[&](const string& resourceId, const string& identity, const bool flight, PRODUCT_PATTERN& output)
		{
			const auto resource = std::find_if(
				document.PresentationResources.begin(),
				document.PresentationResources.end(),
				[&](const auto& row)
				{
					return row.strResourceId == resourceId && row.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
				});

			// 판단 2. document.PresentationResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (resource == document.PresentationResources.end() || !resource->iDurationMs)
			{
				return false;
			}

			PRODUCT_PATTERN staged;
			staged.durationMs = flight ? (logic.Pursuit.iPursuitLifetimeMs ? logic.Pursuit.iPursuitLifetimeMs : 600000u)
									   : resource->iDurationMs;
			staged.pattern.strPatternId = pattern.strPatternId + ".pursuit-preview";
			staged.pattern.iDurationMs = staged.durationMs;
			staged.document.PresentationResources.push_back(*resource);
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE box;
			box.strOccurrenceId = identity;
			box.strResourceId = resourceId;
			box.iDurationMs = staged.durationMs;
			box.Anchor.bFollowBoss = flight;
			box.Effect.bLoopEffectToDuration = flight;
			staged.pattern.PresentationOccurrences.push_back(std::move(box));
			output = std::move(staged);
			return true;
		};
		PRODUCT_PATTERN contact;

		if (!makePresentation(
				logic.Pursuit.strContactVisualId,
				occurrence.strOccurrenceId + ".contact",
				false,
				contact))
		{
			m_strStatus = "Pursuit Preview cannot resolve the saved contact Effect.";
			return;
		}

		const double birthMs = trigger.awaitingPlayer ? std::ceil(double(clockMs) / tickMs) * tickMs : authoredStart;
		auto pivot = owner.rootRecordedPivot;
		string historyStatus;

		// A seek beyond observed history starts a visual epoch from the actual
		// current root and player snapshot. It never invents historical input.
		const bool knownRoot =
			owner.rootHistory && owner.rootHistory->Sample(float(birthMs / 1000.0), pivot, historyStatus);

		if (!knownRoot)
		{
			pivot = owner.rootRecordedPivot;
		}

		const float bossYaw = std::atan2(pivot._31, pivot._33);

		if (!std::isfinite(pivot._41) || !std::isfinite(pivot._42) || !std::isfinite(pivot._43) ||
			!std::isfinite(bossYaw))
		{
			m_strStatus = "Pursuit Preview requires a finite observed boss root.";
			return;
		}

		vector<PURSUIT_PREVIEW_PROJECTILE> staged;

		for (uint32_t wave = 0u; wave < waveCount; ++wave)
		{
			for (uint32_t ordinal = 0u; ordinal < countPerWave; ++ordinal)
			{
				PURSUIT_PREVIEW_PROJECTILE projectile;

				// Same visual and bearing the room derives, GameRoom_BossSimulation.cpp:884 and :901.
				const uint32_t sequence = wave * countPerWave + ordinal;
				const auto suffix = std::to_string(wave) + "." + std::to_string(ordinal);
				const auto identity = owner.key + ":pursuit:" + occurrence.strOccurrenceId + ":" + suffix;

				if (!makePresentation(
						logic.Pursuit.PursuitVisualIds[sequence % logic.Pursuit.PursuitVisualIds.size()],
						occurrence.strOccurrenceId + ".flight." + suffix,
						true,
						projectile.presentation))
				{
					m_strStatus = "Pursuit Preview cannot resolve a saved flight Effect.";
					return;
				}

				projectile.flight.key = identity + ":flight";
				projectile.contact.key = identity + ":contact";
				projectile.targetId = selected ? selected->Snapshot.iNetEntityId : INVALID_NET_ENTITY_ID;
				projectile.birthTickOffset = wave * intervalTicks;

				// Same Saydon +X body-front bearing as the Server (180 degrees from the old back-facing origin).
				constexpr float bodyFrontYaw = XM_PIDIV2;
				const float yaw = bossYaw + bodyFrontYaw + XM_2PI * float(ordinal) / float(countPerWave);
				float4x4_t pose;

				XMStoreFloat4x4(
					&pose,
					XMMatrixRotationY(yaw) * XMMatrixTranslation(
												 pivot._41 + std::sin(yaw) * float(logic.Pursuit.fSpawnRadiusM),
												 pivot._42,
												 pivot._43 + std::cos(yaw) * float(logic.Pursuit.fSpawnRadiusM)));

				// 판단 3. 추적의 기존 표적/시작점은 유지한다. 비추적 wave는 자신의 발생 시각에
				// boss root를 읽어야 하므로 아직 pose를 만들지 않는다.
				if (logic.Pursuit.bPursuitHoming)
				{
					projectile.poses.push_back(pose);
				}

				staged.push_back(std::move(projectile));
			}
		}

		trigger.contactPresentation = std::move(contact);
		trigger.projectiles = std::move(staged);
		trigger.pursuitBirthMs = birthMs;
		trigger.captured = true;

		if (logic.Pursuit.bPursuitHoming)
		{
			poseCount += trigger.projectiles.size();
		}

		if (!logic.Pursuit.bPursuitHoming)
		{
			m_strStatus = "Random card Preview uses repeatable visual directions; Server volleys remain authoritative.";
		}
		else
		{
			m_strStatus =
				knownRoot && double(clockMs) - birthMs < tickMs * 2.0
					? "Pursuit visual Preview follows the lowest eligible NetEntityId; Server target selection remains authoritative."
					: "Pursuit visual seek rebuilt from current observed anchors; this is not recorded Server history.";
		}
	}

	const double ageMs = double(clockMs) - trigger.pursuitBirthMs;

	if (ageMs < 0.0)
	{
		stop();
		return;
	}

	const auto requestedTick = static_cast<uint32_t>((std::min)(double(maxTicks), std::floor(ageMs / tickMs + 1.e-5)));
	const auto lifetimeTick = logic.Pursuit.iPursuitLifetimeMs
								  ? static_cast<uint32_t>(std::ceil(double(logic.Pursuit.iPursuitLifetimeMs) / tickMs))
								  : maxTicks;

	// 서버와 같은 wave/ordinal 혼합과 24-bit 균등 분포를 사용한다. Preview에는
	// 서버의 patternSequence/entity seed가 없으므로 stable ID로 고정하여 seek마다
	// 카드 방향이 바뀌지 않게 한다. 실제 서버의 무작위 발사를 재연한 기록은 아니다.
	uint32_t previewSeed = 747796405u;

	for (const unsigned char ch : pattern.strPatternId)
	{
		previewSeed = (previewSeed ^ ch) * 16777619u;
	}

	const auto randomYaw = [&](const uint32_t wave, const uint32_t ordinal)
	{
		uint32_t value = previewSeed ^ (wave * 2891336453u) ^ (ordinal * 277803737u);

		for (const unsigned char ch : occurrence.strOccurrenceId)
		{
			value = (value ^ ch) * 16777619u;
		}

		value ^= value >> 16u;
		value *= 2246822519u;
		value ^= value >> 13u;
		return float(value & 0x00ffffffu) / 16777216.f * XM_2PI;
	};

	for (size_t projectileIndex = 0u; projectileIndex < trigger.projectiles.size(); ++projectileIndex)
	{
		auto& projectile = trigger.projectiles[projectileIndex];

		// Each wave runs on its own clock offset from the trigger birth, so a
		// later wave stays unborn until the authored interval has elapsed.
		if (requestedTick < projectile.birthTickOffset)
		{
			Stop_Session(projectile.flight);
			Stop_Session(projectile.contact);
			continue;
		}

		const uint32_t localTick = requestedTick - projectile.birthTickOffset;
		const double localAgeMs = ageMs - double(projectile.birthTickOffset) * tickMs;

		// 판단 4. projectile.poses에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (projectile.poses.empty())
		{
			if (poseCount >= maxPoses)
			{
				stop();
				m_strStatus = "Pursuit Preview reached its 65536-pose history bound.";
				return;
			}

			// 뒤 wave도 첫 wave 위치에 고정하지 않는다. 기록된 발생 시각 root를
			// 우선하며 관찰되지 않은 seek 구간만 현재 root에서 시각 후보를 재구성한다.
			const float birthSeconds =
				float((trigger.pursuitBirthMs + double(projectile.birthTickOffset) * tickMs) / 1000.0);
			auto pivot = owner.rootRecordedPivot;
			string historyStatus;

			if (owner.rootHistory)
			{
				owner.rootHistory->Sample(birthSeconds, pivot, historyStatus);
			}

			// 판단 4-1. pivot._41가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(pivot._41) || !std::isfinite(pivot._42) || !std::isfinite(pivot._43))
			{
				stop();
				m_strStatus = "Pursuit Preview requires a finite observed wave root.";
				return;
			}

			const auto sequence = static_cast<uint32_t>(projectileIndex);
			const float yaw = randomYaw(sequence / countPerWave, sequence % countPerWave);
			float4x4_t pose;

			XMStoreFloat4x4(
				&pose,
				XMMatrixRotationY(yaw) * XMMatrixTranslation(
											 pivot._41 + std::sin(yaw) * float(logic.Pursuit.fSpawnRadiusM),
											 pivot._42,
											 pivot._43 + std::cos(yaw) * float(logic.Pursuit.fSpawnRadiusM)));
			projectile.poses.push_back(pose);
			++poseCount;
		}

		// The snapshot is fixed throughout an unobserved seek rebuild. A later
		// live tick observes a new input; paused/rewound stored ticks do not.
		const auto* target = findPlayer(projectile.targetId);

		while (projectile.terminalTick == UINT32_MAX && projectile.poses.size() <= localTick)
		{
			if (poseCount >= maxPoses)
			{
				stop();
				m_strStatus = "Pursuit Preview reached its 65536-pose history bound.";
				return;
			}

			const auto tick = static_cast<uint32_t>(projectile.poses.size());
			auto next = projectile.poses.back();
			const auto previous = next;

			if (logic.Pursuit.bPursuitHoming && !target)
			{
				projectile.terminalTick = tick;
				projectile.contactBurst = false;
				m_strStatus = "Pursuit visual target became ineligible; this preview projectile was released.";
			}
			else
			{
				float yaw = std::atan2(previous._31, previous._33);
				float height = previous._42;
				float step = float(logic.Pursuit.fPursuitSpeedMps) / 30.f;

				if (logic.Pursuit.bPursuitHoming)
				{
					const auto& snapshot = target->Snapshot;
					const float dx = snapshot.fPositionX - previous._41, dz = snapshot.fPositionZ - previous._43;
					const float distance = std::hypot(dx, dz);

					if (distance > .000001f)
					{
						yaw = std::atan2(dx, dz);
					}

					height = snapshot.fPositionY;
					step = (std::min)(step, distance);
				}

				// 판단 5. 비추적은 발사 yaw/Y를 보존한다. 두 방식 모두 마지막 tick 이동을
				// 남은 거리로 자른 뒤 접촉, 수명/거리 종료 순서로 같은 폭발을 사용한다.
				if (logic.Pursuit.fPursuitMaxDistanceM > 0.0)
				{
					step =
						(std::min)(step,
								   (std::max)(0.f, float(logic.Pursuit.fPursuitMaxDistanceM) - projectile.traveledM));
				}

				projectile.traveledM += step;
				XMStoreFloat4x4(
					&next,
					XMMatrixRotationY(yaw) * XMMatrixTranslation(
												 previous._41 + std::sin(yaw) * step,
												 height,
												 previous._43 + std::cos(yaw) * step));

				const KOUKU_CARD_PRESENTATION_VIEW* contacted = nullptr;

				for (const auto& player : m_LogicPreviewPlayers)
				{
					// 판단 6. 이번 순회가 찾는 엔티티 ID는 projectile다. player.Snapshot.iNetEntityId가 다른 항목에는 같은 처리를 적용하지 않는다.
					if (!eligible(player) ||
						(logic.Pursuit.bPursuitHoming && player.Snapshot.iNetEntityId != projectile.targetId))
					{
						continue;
					}

					const auto& snapshot = player.Snapshot;
					const CombatCollision::CIRCLE_XZ circle{
						snapshot.fPositionX,
						snapshot.fPositionZ,
						float(logic.Pursuit.fContactRadiusM) + WorldCollision::PLAYER_HALF_EXTENT_X};

					if (CombatCollision::Segment_IntersectsCircle(
							previous._41,
							previous._43,
							next._41,
							next._43,
							circle))
					{
						contacted = &player;
						break;
					}
				}

				const bool expired = (logic.Pursuit.iPursuitLifetimeMs && tick >= lifetimeTick) ||
									 (logic.Pursuit.fPursuitMaxDistanceM > 0.0 &&
									  projectile.traveledM >= float(logic.Pursuit.fPursuitMaxDistanceM));

				if (contacted || expired)
				{
					if (contacted)
					{
						next._41 = contacted->Snapshot.fPositionX;
						next._42 = contacted->Snapshot.fPositionY;
						next._43 = contacted->Snapshot.fPositionZ;
					}

					projectile.terminalTick = tick;
					projectile.contactBurst = true;
				}
			}

			projectile.poses.push_back(next);
			++poseCount;
		}

		if (localTick >= projectile.terminalTick)
		{
			Stop_Session(projectile.flight);

			const double contactAgeMs = localAgeMs - double(projectile.terminalTick) * tickMs;

			if (!projectile.contactBurst || contactAgeMs >= trigger.contactPresentation.durationMs)
			{
				Stop_Session(projectile.contact);
			}
			else
			{
				Sample(
					projectile.contact,
					trigger.contactPresentation.document,
					trigger.contactPresentation.pattern,
					float(contactAgeMs),
					paused,
					projectile.poses.back(),
					nullptr);
			}
		}
		else
		{
			Stop_Session(projectile.contact);

			if (!projectile.flight.rootHistory)
			{
				projectile.flight.rootHistory = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();
			}

			string historyStatus;

			for (size_t tick = 0u; tick < projectile.poses.size(); ++tick)
			{
				const float seconds = float(double(tick) / 30.0);

				if (seconds <= projectile.flight.rootRecordedSeconds)
				{
					continue;
				}

				if (!projectile.flight.rootHistory->Record(seconds, projectile.poses[tick], false, historyStatus))
				{
					m_strStatus = historyStatus;
					stop();
					return;
				}

				projectile.flight.rootRecordedSeconds = seconds;
				projectile.flight.rootRecordedPivot = projectile.poses[tick];
			}

			Sample(
				projectile.flight,
				projectile.presentation.document,
				projectile.presentation.pattern,
				float(localAgeMs),
				paused,
				projectile.poses[localTick],
				nullptr);
		}
	}
}

// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Stop_Preview
// 로직 미리보기에서 유지하던 연출과 대상 추적 상태를 정리한다.
void CKoukuSaydonPresentationPlayer::Clear_LogicPreview()
{
	// 판단 1. 로직 미리보기 하나가 여러 소환·투사체 세션을 만들 수 있다. 소유 목록을 비우기 전에 각 재생을 멈춰 파생
	// 연출이 화면에 남지 않게 한다.
	for (auto& [owner, triggers] : m_LogicPreviewTriggers)
	{
		for (auto& [id, trigger] : triggers)
		{
			for (auto& spawn : trigger.spawns)
			{
				Stop_Session(spawn.session);
			}

			for (auto& projectile : trigger.projectiles)
			{
				Stop_Session(projectile.flight);
				Stop_Session(projectile.contact);
			}
		}
	}

	m_LogicPreviewTriggers.clear();
}

NS_END
