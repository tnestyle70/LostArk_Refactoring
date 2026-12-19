// 저장된 발탄 원본 월드 시퀀스를 읽어 시네마틱별 이펙트 리소스·시작 시각·길이 목록을 구성한다.

#include "ValtanCinematicEffectLibrary.h"
#include "ProjectDataRoot.h"
#include "WorldSequenceDocument.h"

// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Refresh_ValtanCinematicEffectLibrary
// 발탄 시네마틱 이펙트 라이브러리의 에셋 정의를 불러와 참조 가능한 목록을 구성한다.

bool Client::Load_ValtanCinematicEffectLibrary(VALTAN_CINEMATIC_EFFECT_LIBRARY& output, string& status)
{
	constexpr const char* areaId = "LV_LUT_HEARTRB_ED";
	VALTAN_CINEMATIC_EFFECT_LIBRARY staged;
	staged.SourcePath =
		CProjectDataRoot::Resolve("Maps/Authoring/LV_LUT_HEARTRB_ED/LV_LUT_HEARTRB_ED.worldsequences.json");
	CWorldSequenceDocument document;

	// These cinematic actors are document-owned OBJECT_RESOURCE bindings;
	// never manufacture external Map/Deploy placements to admit another route.
	if (staged.SourcePath.empty() || !document.Load(staged.SourcePath, areaId, {}, {}, status))
	{
		status = "Cinematic Effect library kept its previous list: " + status;
		return false;
	}

	for (const auto& route : VALTAN_SOURCE_CINEMATIC_ROUTES)
	{
		VALTAN_CINEMATIC_EFFECT_GROUP group;
		group.strPatternId = route.patternId;
		group.strInstanceId = "world.sequence.instance.valtan.source-preview." + string(route.suffix);

		const auto* instance = document.Find_Instance(group.strInstanceId);
		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		if (!instance || !instance->enabled || !sequence)
		{
			status = "Cinematic Effect library kept its previous list; source instance is absent or disabled: " +
					 group.strInstanceId;
			return false;
		}

		group.strSequenceId = sequence->sequenceId;
		group.strDisplayName.assign(reinterpret_cast<const char*>(route.displayName.data()), route.displayName.size());
		group.strSourceDisplayName = sequence->displayName;
		group.iDurationMs = sequence->durationMs;

		// 판단 1. group.Effects에 넣을 값은 sequence->effectTracks의 각 항목에서 가져온다.
		for (const auto& track : sequence->effectTracks)
		{
			VALTAN_CINEMATIC_EFFECT_OCCURRENCE effect;
			effect.strTrackId = track.effectTrackId;
			effect.Key.strStableId = track.resourceId;
			effect.Key.eOwnerKind = track.resourceKind == "V1_EFFECT" ? EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT
									: track.resourceKind == "LEAF"    ? EFFECT_RESOURCE_OWNER_KIND::V2_LEAF
									: track.resourceKind == "GROUP"   ? EFFECT_RESOURCE_OWNER_KIND::V2_GROUP
																	  : EFFECT_RESOURCE_OWNER_KIND::END;

			if (!effect.Key.Is_Valid())
			{
				status =
					"Cinematic Effect library kept its previous list; unsupported resource: " + track.effectTrackId;
				return false;
			}

			effect.iStartMs = sequence->EffectStartMs(track);
			effect.iDurationMs = track.durationMs;
			effect.bLoopEffectToDuration = track.loopEffectToDuration;
			effect.bFitEffectToDuration = track.fitEffectToDuration;
			group.Effects.push_back(std::move(effect));
		}

		staged.Groups.push_back(std::move(group));
	}

	output = std::move(staged);
	status =
		"Saved cinematic sequence Effects loaded. Preview opens one Effect; Complete Play uses the published sequence.";

	return true;
}
