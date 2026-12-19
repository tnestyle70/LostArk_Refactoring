#include "SequencerPreviewWorld.h"
#include "Shared_Macros.h"
#include "EffectV2_Catalog.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_KoukuSaydonArena.h"
#include "ProjectDataRoot.h"
#include "WorldGameplayDocument.h"
#include "WorldSequenceDocument.h"
#include "WorldSequencePlayer.h"

NS_BEGIN(Client::SequencerPreview)

KOUKU_SAYDON_COMPOSITION_PATTERN Build_ResourcePreviewPattern(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	KOUKU_PRESENTATION_PREVIEW_REQUEST& resourcePreview,
	const string& selectedPatternId)
{
	KOUKU_SAYDON_COMPOSITION_PATTERN resourcePattern;
	resourcePattern.strPatternId = "preview.kouku.resource";

	// 리소스 시청용 임시 pattern은 현재 선택한 보스 문맥을 사용한다.
	// 이 임시 배치는 Timeline occurrence의 저작 anchor를 덮어쓰지 않는다.
	if (resourcePreview.Resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
		(resourcePreview.Resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::LIGHT &&
		 resourcePreview.Occurrence.Anchor.strAnchorKind == "BOSS"))
	{
		const auto selected =
			std::ranges::find(document.Patterns, selectedPatternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

		if (selected != document.Patterns.end() && selected->strLoadError.empty())
		{
			resourcePattern.strActorProfileId = selected->strActorProfileId;
			resourcePattern.strGateId = selected->strGateId;
			resourcePattern.strTargetBossPlacementId = selected->strTargetBossPlacementId;
		}
	}

	KOUKU_SAYDON_COMPOSITION_STAGE stage;
	stage.strStageId = "preview.resource.stage";
	stage.iDurationMs = resourcePreview.Occurrence.iDurationMs;
	resourcePattern.Stages.push_back(stage);

	if (resourcePreview.Resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::WORLD)
	{
		if (!resourcePreview.WorldBoxes.empty())
		{
			resourcePattern.WorldOccurrences = resourcePreview.WorldBoxes;
			resourcePattern.Stages.front().iDurationMs = 600000u;
		}
		else
		{
			if (resourcePreview.Resource.strResourceId.empty())
			{
				KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION world;
				world.strWorldId = "preview.resource.world-definition";
				world.strDisplayName = resourcePreview.Resource.strDisplayName;
				world.strSequenceInstanceId = resourcePreview.Resource.strAssetId;
				world.PositionOffset = resourcePreview.Occurrence.Transform.PositionOffset;
				document.Worlds.push_back(world);
				resourcePreview.Resource.strResourceId = world.strWorldId;
			}

			KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE box;
			box.strWorldId = resourcePreview.Resource.strResourceId;
			box.strOccurrenceId = "preview.resource.world";
			box.iDurationMs = resourcePreview.Occurrence.iDurationMs;
			resourcePattern.WorldOccurrences.push_back(box);

			const auto world = std::ranges::find(
				document.Worlds,
				box.strWorldId,
				&KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);

			if (world != document.Worlds.end() && !world->strCompanionEffectResourceId.empty())
			{
				KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE effect;
				effect.strOccurrenceId = "preview.resource.world.effect";
				effect.strResourceId = world->strCompanionEffectResourceId;
				effect.Anchor.strWorldOccurrenceId = box.strOccurrenceId;
				effect.iDurationMs = box.iDurationMs;
				resourcePattern.PresentationOccurrences.push_back(std::move(effect));
			}
		}
	}
	else
	{
		if (resourcePreview.Resource.strResourceId.empty())
		{
			resourcePreview.Resource.strResourceId = "preview.resource";
		}

		resourcePreview.Occurrence.strResourceId = resourcePreview.Resource.strResourceId;

		if (resourcePreview.Occurrence.strOccurrenceId.empty())
		{
			resourcePreview.Occurrence.strOccurrenceId = "preview.resource.occurrence";
		}

		resourcePreview.Occurrence.iStartMs = 0u;

		const auto existing = std::ranges::find(
			document.PresentationResources,
			resourcePreview.Resource.strResourceId,
			&KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::strResourceId);

		// 판단 1. document.PresentationResources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 document.PresentationResources에
		// 결과를 추가한다.
		if (existing == document.PresentationResources.end())
		{
			document.PresentationResources.push_back(resourcePreview.Resource);
		}
		else
		{
			*existing = resourcePreview.Resource;
		}

		resourcePattern.PresentationOccurrences.push_back(resourcePreview.Occurrence);

		if (resourcePreview.Occurrence.Anchor.strAnchorKind == "WORLD")
		{
			KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE worldBox;
			worldBox.strWorldId = resourcePreview.Occurrence.Anchor.strWorldId;
			worldBox.strOccurrenceId = "preview.resource.anchor";
			worldBox.iDurationMs = resourcePreview.Occurrence.iDurationMs;
			resourcePattern.WorldOccurrences.push_back(worldBox);
		}
	}

	return resourcePattern;
}

// World 리소스의 Boss anchor를 확인한 뒤 선택 Pattern의 actor 정보를 임시 Pattern에 복사한다.
bool Resolve_KoukuWorldPreviewActor(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const CWorldSequenceDocument& sequences,
	const string& selectedPatternId,
	KOUKU_SAYDON_COMPOSITION_PATTERN& resourcePattern,
	bool& requiresActor,
	string& status)
{
	requiresActor = false;
	string requiredArchetype;

	for (const auto& box : resourcePattern.WorldOccurrences)
	{
		const auto world =
			std::ranges::find(document.Worlds, box.strWorldId, &KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);

		// 판단 1. document.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (world == document.Worlds.end())
		{
			status = "World Object Preview has no saved resource: " + box.strWorldId;
			return false;
		}

		const auto* group = sequences.Find_ObjectResource(world->strSequenceInstanceId);
		const vector<string> ids = group && !group->motionInstanceIds.empty()
									   ? group->motionInstanceIds
									   : vector<string>{world->strSequenceInstanceId};

		// 그룹 ID 자체는 Motion이 아니다. 같은 기존 actor 검증을 활성 member마다 적용한다.
		for (const auto& id : ids)
		{
			const auto* instance = sequences.Find_Instance(id);

			if (instance && !instance->enabled && group)
			{
				continue;
			}

			// 판단 2. instance의 멤버 anchorKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!instance || !instance->enabled)
			{
				status = "World Object Preview has no enabled motion: " + id;
				return false;
			}

			if (instance->anchorKind != "BOSS")
			{
				continue;
			}

			for (const auto& binding : instance->bindings)
			{
				if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
				{
					continue;
				}

				const auto* object = sequences.Find_ObjectResource(binding.targetId);

				if (!object || object->anchorBossArchetypeId.empty())
				{
					status = "World Object Preview has no exact Boss anchor: " + binding.targetId;
					return false;
				}

				if (!requiredArchetype.empty() && requiredArchetype != object->anchorBossArchetypeId)
				{
					status = "World Object Preview contains different Boss anchors; preview their Patterns separately.";
					return false;
				}

				requiredArchetype = object->anchorBossArchetypeId;
				requiresActor = true;
			}
		}
	}

	if (!requiresActor)
	{
		return true;
	}

	const auto selected =
		std::ranges::find(document.Patterns, selectedPatternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	if (selected == document.Patterns.end() || !selected->strLoadError.empty() || selected->strActorProfileId.empty() ||
		selected->strGateId.empty() ||
		CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(selected->strTargetBossPlacementId) !=
			requiredArchetype)
	{
		status = "World Object Preview requires its Boss Pattern to be selected: " + requiredArchetype;
		return false;
	}

	resourcePattern.strActorProfileId = selected->strActorProfileId;
	resourcePattern.strGateId = selected->strGateId;
	resourcePattern.strTargetBossPlacementId = selected->strTargetBossPlacementId;

	return true;
}

// 리소스 버튼 전용 임시 Pattern을 구성한다. 같은 저장 모션의 명시 companion만
// 복원하고 실제 Timeline Pattern은 건드리지 않는다. 화면 companion이 없는 MAP alias는
// 저장 배치를 빌려 재생하고, 독립 모델만 플레이어 앞의 출생 위치로 이동시킨다.
bool Prepare_KoukuWorldResourcePreview(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const CWorldSequenceDocument& sequences,
	KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	bool& previewAtCharacter,
	string& status)
{
	if (pattern.WorldOccurrences.size() != 1u)
	{
		status = "World resource preview requires one selected resource.";
		return false;
	}

	const auto& box = pattern.WorldOccurrences.front();
	const auto world =
		std::ranges::find(document.Worlds, box.strWorldId, &KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);

	// 판단 1. document.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (world == document.Worlds.end())
	{
		status = "World resource preview definition is unavailable.";
		return false;
	}

	const auto* group = sequences.Find_ObjectResource(world->strSequenceInstanceId);
	const vector<string> ids = group && !group->motionInstanceIds.empty()
								   ? group->motionInstanceIds
								   : vector<string>{world->strSequenceInstanceId};
	bool sharedPlacement = false;
	bool mapOnly = true;

	for (const auto& id : ids)
	{
		const auto* instance = sequences.Find_Instance(id);

		if (instance && !instance->enabled && group)
		{
			continue;
		}

		// 판단 2. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!instance || !instance->enabled || instance->bindings.empty())
		{
			status = "World resource preview motion is unavailable: " + id;
			return false;
		}

		for (const auto& binding : instance->bindings)
		{
			sharedPlacement |= binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE;
			mapOnly &= binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT;
		}
	}

	// 같은 저장 모션에 명시된 companion만 모으고 서로 다른 연결은 거부한다.
	string companionId = world->strCompanionEffectResourceId;

	// 판단 3. Default Object와 같은 모션의 비기본 World 행도 동일한 명시 association을 소비한다.
	// 서로 다른 companion을 가진 모션은 추측해 하나를 선택하지 않는다.
	for (const auto& row : document.Worlds)
	{
		// 판단 3-1. 이번 순회의 ID 기준은 world이다. row.strSequenceInstanceId 값이 다르면 이 항목을 건너뛴다.
		if (row.strSequenceInstanceId != world->strSequenceInstanceId || row.strCompanionEffectResourceId.empty())
		{
			continue;
		}

		if (!companionId.empty() && companionId != row.strCompanionEffectResourceId)
		{
			status = "World resource preview has conflicting screen companions.";
			return false;
		}

		companionId = row.strCompanionEffectResourceId;
	}

	bool alias = false;

	for (const auto& object : sequences.Get_ObjectResources())
	{
		if (object.modelAssetId.empty() && object.sequenceInstanceId == world->strSequenceInstanceId)
		{
			alias = true;
			break;
		}
	}

	if (sharedPlacement && (!mapOnly || !alias))
	{
		status =
			"Near-character preview is unavailable for this shared map/deploy object. Use its authored Pattern placement.";
		return false;
	}

	if (!companionId.empty())
	{
		const auto resource = std::ranges::find(
			document.PresentationResources,
			companionId,
			&KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::strResourceId);

		if (resource == document.PresentationResources.end() ||
			resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
			(sharedPlacement && resource->strResourceKind != "GROUP" && resource->strResourceKind != "LEAF"))
		{
			status = "World resource preview screen companion is unavailable: " + companionId;
			return false;
		}

		if (sharedPlacement)
		{
			// GROUP/LEAF 이름만으로 화면 효과를 가정하지 않는다. 기존 Object Tool과
			// 동일한 strict catalog snapshot에서 전체 leaf가 ScreenPost인지 확인한다.
			shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot;

			if (!CEffectV2Catalog::Get().Load_ResourceSnapshot(
					resource->strResourceKind == "GROUP" ? EFFECT_V2_RESOURCE_KIND::GROUP
														 : EFFECT_V2_RESOURCE_KIND::LEAF,
					resource->strAssetId,
					snapshot,
					status))
			{
				return false;
			}

			const auto& documents = snapshot->Get_Documents();

			if (documents.empty() ||
				std::ranges::count(documents, EFFECT_V2_TYPE::SCREEN_POST, &EFFECT_V2_DOCUMENT::eType) !=
					static_cast<ptrdiff_t>(documents.size()))
			{
				status =
					"Object alias companion includes a world Effect; play its complete Composition to preserve that anchor.";
				return false;
			}
		}

		world->strCompanionEffectResourceId = companionId;

		auto effect = std::ranges::find(
			pattern.PresentationOccurrences,
			"preview.resource.world.effect",
			&KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

		if (effect == pattern.PresentationOccurrences.end())
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE value;
			value.strOccurrenceId = "preview.resource.world.effect";
			value.iDurationMs = box.iDurationMs;
			pattern.PresentationOccurrences.push_back(std::move(value));
			effect = std::prev(pattern.PresentationOccurrences.end());
		}

		effect->strResourceId = companionId;
		effect->Anchor.strWorldOccurrenceId = sharedPlacement ? string{} : box.strOccurrenceId;
	}

	if (sharedPlacement && !companionId.empty())
	{
		pattern.WorldOccurrences.clear();
		status = "Screen companion preview only; the shared map object stays at its saved placement.";
	}

	// MAP alias는 기존 Level의 배치 차용/복원 경로를 사용한다. 독립 모델 전용
	// birth pose 조회에 보내면 modelAssetId가 없는 룰렛 같은 배치를 다시 거절한다.
	previewAtCharacter = !sharedPlacement;

	return true;
}

// World 배치별 cue를 모두 준비한 뒤 Level의 기존 미리보기 진입점에 한 번 전달한다.
bool Begin_KoukuWorldPreview(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	string& status,
	const CWorldSequenceDocument* sourceDocument,
	const bool previewAtCharacter)
{
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. arena의 멤버 Get_WorldSequenceDocument에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!arena)
	{
		status = "World preview requires the KoukuSaydon Arena.";
		return false;
	}

	vector<CLevel_KoukuSaydonArena::COMPOSITION_WORLD_PREVIEW_CUE> cues;
	CWorldGameplayDocument placements;
	bool loaded = false;

	for (const auto& box : pattern.WorldOccurrences)
	{
		const auto def =
			std::ranges::find(document.Worlds, box.strWorldId, &KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);

		// 판단 2. document.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (def == document.Worlds.end())
		{
			status = "World box refers to an unknown resource.";
			return false;
		}

		// 저장 offset을 기준으로 플레이어 앞 또는 보스 출생 위치의 보정만 적용한다.
		float3_t offset(
			static_cast<float>(def->PositionOffset[0]),
			static_cast<float>(def->PositionOffset[1]),
			static_cast<float>(def->PositionOffset[2]));

		if (previewAtCharacter)
		{
			const auto& sequences = sourceDocument ? *sourceDocument : arena->Get_WorldSequenceDocument();
			const auto* instance = sequences.Find_Instance(def->strSequenceInstanceId);
			const auto* group = sequences.Find_ObjectResource(def->strSequenceInstanceId);

			// 판단 3. instance의 멤버 anchorKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!instance && (!group || group->motionInstanceIds.empty()))
			{
				status = "Resource preview has no saved default motion.";
				return false;
			}

			if ((instance && instance->anchorKind == "WORLD") || (group && group->anchorKind == "WORLD"))
			{
				float3_t baseline, position;

				if (!CWorldSequencePlayer::Try_GetObjectPreviewOrigin(
						sequences,
						def->strSequenceInstanceId,
						baseline,
						status) ||
					!arena->Try_Get_AuthoringForwardPlacement(position, status))
				{
					return false;
				}

				offset = {position.x - baseline.x, position.y - baseline.y, position.z - baseline.z};
			}
		}
		else if (!box.Placement && def->strAnchorKind == "BOSS_SPAWN")
		{
			if (!loaded)
			{
				if (!placements.Load(
						CProjectDataRoot::Resolve(
							std::filesystem::path("Worlds") / document.strAreaId / "Gameplay.world.json"),
						document.strAreaId,
						status))
				{
					return false;
				}

				loaded = true;
			}

			string placementId = document.strBossPlacementId;
			const auto gate = arena->Get_ActiveDebugGate();
			const auto& gates = arena->Get_DebugGates();

			// 판단 4. gate를 gates의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (gate < gates.size() && gates[gate].pTestPlacementId)
			{
				placementId = gates[gate].pTestPlacementId;
			}

			const auto* boss = placements.Find(placementId);

			if (!boss)
			{
				status = "World preview cannot resolve the boss spawn placement.";
				return false;
			}

			offset.x += boss->position.x - static_cast<float>(def->AnchorPosition[0]);
			offset.y += boss->position.y - static_cast<float>(def->AnchorPosition[1]);
			offset.z += boss->position.z - static_cast<float>(def->AnchorPosition[2]);
		}

		// 명시 배치가 있으면 위치·각도·배율을 그대로 복사한다.
		optional<CWorldSequencePlayer::OBJECT_PLACEMENT> placement;

		if (box.Placement)
		{
			const auto& value = *box.Placement;
			placement = CWorldSequencePlayer::OBJECT_PLACEMENT{
				{float(value.Position[0]), float(value.Position[1]), float(value.Position[2])},
				{float(value.RotationDegrees[0]), float(value.RotationDegrees[1]), float(value.RotationDegrees[2])},
				{float(value.Scale[0]), float(value.Scale[1]), float(value.Scale[2])}};
		}

		// 변환이 끝난 배치만 지역 목록에 넣는다. Level의 재생 상태 변경은 아래 최종 호출이 맡는다.
		cues.push_back(
			{box.strOccurrenceId,
			 def->strSequenceInstanceId,
			 box.iStartMs,
			 box.iDurationMs,
			 box.fPlaybackSpeed,
			 offset,
			 placement,
			 previewAtCharacter ? CKoukuSaydonPresentationPlayer::WORLD_EMISSION_ANCHOR{}
								: CKoukuSaydonPresentationPlayer::Make_WorldEmissionAnchor(pattern, *def, box),
			 previewAtCharacter
				 ? string{}
				 : string(CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(pattern.strTargetBossPlacementId)),
			 previewAtCharacter ? string{} : pattern.strActorProfileId});
	}

	return arena->Debug_BeginCompositionWorldPreview(pattern.strPatternId, std::move(cues), status, sourceDocument);
}

NS_END
