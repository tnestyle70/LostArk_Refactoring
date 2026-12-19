// 선택한 쿠크 패턴·번들에서 배우와 소품을 구성하고 이펙트 편집 시각에 맞춰 공용 모델 미리보기를 제어한다.

#include "EffectCompositionModelPreview.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "KoukuSaydonCompositionDocument.h"
#include "DataJson.h"
#include "Loading_EffectDocumentCodec.h"
#include "ActorObject.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_KoukuSaydonArena.h"
#include "ProjectDataRoot.h"

NS_BEGIN(EffectCompositionModelPreviewPrivate)

constexpr uint32_t MAX_TIME_MS = 600000u;

// 대표 호출 위치 · Read_ModelProjection (out에 staged.strCompositionId 전달)
// key로 지정한 JSON 값을 문자열 형식으로 읽는다. 해석된 결과는 out에 기록한다.
bool Text(const DATA_JSON_VALUE& source, const char* key, string& out)
{
	const auto* value = source.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_String())
	{
		return false;
	}

	out = value->Get_String();

	return true;
}

// 대표 호출 위치 · Read_ModelProjection (out에 staged.iFormatVersion 전달)
// key로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 out에 기록한다.
bool Unsigned(const DATA_JSON_VALUE& source, const char* key, uint32_t& out, uint32_t maximum = MAX_TIME_MS)
{
	const auto* value = source.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Number())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0 || number > maximum || std::floor(number) != number)
	{
		return false;
	}

	out = static_cast<uint32_t>(number);

	return true;
}

// 대표 호출 위치 · Read_ModelProjection (status에 pattern.strLoadError 전달)
// 모델 미리보기의 진단 문구를 status에 덧붙인다. 기존 설명이 있으면 공백으로 구분해 앞선 오류도 보존한다.
void Problem(string& status, const string& message)
{
	if (!status.empty())
	{
		status += " ";
	}

	status += message;
}

// This fallback is a display projection, never a writable Composition document.
// An unrelated Logic/Effect catalog error must not erase the saved model rows.
// 호출 위치 · CEffectCompositionModelPreview::Reload
// staged의 값을 출력 참조 out로 옮긴다.
bool Read_ModelProjection(const string& bytes, KOUKU_SAYDON_COMPOSITION_DOCUMENT& out, string& status)
{
	DATA_JSON_VALUE root;

	// 판단 1. Text도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(bytes, root, status) || !root.Is_Object())
	{
		return false;
	}

	string schema;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged;
	const auto* patterns = root.Find("patterns");

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 patterns의 JSON 형식을 먼저 확인한다.
	if (!Text(root, "schema", schema) || schema != "lostark.kouku-saydon-composition" ||
		!Unsigned(root, "formatVersion", staged.iFormatVersion, 3u) || staged.iFormatVersion != 3u ||
		!Unsigned(root, "revision", staged.iRevision, (numeric_limits<uint32_t>::max)() - 1u) || !staged.iRevision ||
		!Unsigned(root, "fixedTickHz", staged.iFixedTickHz, 30u) || staged.iFixedTickHz != 30u || !patterns ||
		!patterns->Is_Array() || patterns->Get_Array().size() > 4096u)
	{
		status = "Model reference requires a valid v3 Composition header and patterns array.";
		return false;
	}

	Text(root, "compositionId", staged.strCompositionId);
	Text(root, "areaId", staged.strAreaId);

	// Keep only the stable Effect-to-pattern join used by model selection.
	// This projection does not admit or play these presentation resources.
	if (const auto* resources = root.Find("presentationResources"); resources && resources->Is_Array())
	{
		// 판단 3. staged.PresentationResources에 넣을 값은 resources->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : resources->Get_Array())
		{
			string kind;
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;

			if (Text(value, "kind", kind) && kind == "EFFECT" && Text(value, "resourceId", resource.strResourceId) &&
				!resource.strResourceId.empty() && Text(value, "assetId", resource.strAssetId) &&
				!resource.strAssetId.empty() && Text(value, "resourceKind", resource.strResourceKind) &&
				(resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT"))
			{
				staged.PresentationResources.push_back(std::move(resource));
			}
		}
	}

	set<string> ids;

	for (const auto& value : patterns->Get_Array())
	{
		auto& pattern = staged.Patterns.emplace_back();

		Text(value, "patternId", pattern.strPatternId);
		Text(value, "displayName", pattern.strDisplayName);
		Text(value, "authoringStatus", pattern.strAuthoringStatus);
		Text(value, "actorProfileId", pattern.strActorProfileId);
		pattern.strGateId.clear();
		Text(value, "gateId", pattern.strGateId);

		if (value.Find("folderId") && (!Text(value, "folderId", pattern.strFolderId) || pattern.strFolderId.empty()))
		{
			Problem(pattern.strLoadError, "Invalid saved parent identity.");
		}

		Text(value, "targetBossPlacementId", pattern.strTargetBossPlacementId);

		// 판단 4. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 Problem을 호출한다.
		if (pattern.strPatternId.empty() || !ids.insert(pattern.strPatternId).second ||
			!CKoukuSaydonCompositionDocument::Is_KnownGate(pattern.strGateId) ||
			CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(pattern.strTargetBossPlacementId) !=
				pattern.strActorProfileId ||
			CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(pattern.strGateId, pattern.strActorProfileId) !=
				pattern.strTargetBossPlacementId)
		{
			Problem(pattern.strLoadError, "Invalid model reference identity or target.");
		}

		if (const auto* yaw = value.Find("resetBossYawDegrees");
			yaw && yaw->Is_Number() && std::isfinite(yaw->Get_Number()))
		{
			pattern.ResetBossYawDegrees = yaw->Get_Number();
		}

		const auto* stages = value.Find("stages");

		if (!stages || !stages->Is_Array() || stages->Get_Array().size() > 1024u)
		{
			Problem(pattern.strLoadError, "Missing or invalid stages.");
			continue;
		}

		uint64_t duration = 0u;

		for (const auto& stageValue : stages->Get_Array())
		{
			auto& stage = pattern.Stages.emplace_back();

			Text(stageValue, "stageId", stage.strStageId);
			Text(stageValue, "actionId", stage.strActionId);
			Text(stageValue, "stageKind", stage.strStageKind);

			if (stage.strStageId.empty() || !Unsigned(stageValue, "durationMs", stage.iDurationMs) ||
				!stage.iDurationMs)
			{
				Problem(pattern.strLoadError, "Invalid stage identity or duration.");
			}

			duration += stage.iDurationMs;

			const auto* clips = stageValue.Find("animationOccurrences");

			if (!clips || !clips->Is_Array() || clips->Get_Array().size() > 4096u)
			{
				Problem(pattern.strLoadError, "Missing or invalid animationOccurrences.");
				continue;
			}

			for (const auto& clipValue : clips->Get_Array())
			{
				auto& clip = stage.AnimationOccurrences.emplace_back();

				Text(clipValue, "occurrenceId", clip.strOccurrenceId);
				Text(clipValue, "profileId", clip.strProfileId);
				Text(clipValue, "runtimeClip", clip.strRuntimeClip);
				Text(clipValue, "sourceStageId", clip.strSourceStageId);
				Text(clipValue, "sourceSlotId", clip.strSourceSlotId);
				Text(clipValue, "referenceRevision", clip.strReferenceRevision);
				Text(clipValue, "endPolicy", clip.strEndPolicy);
				Unsigned(clipValue, "sourceActionId", clip.iSourceActionId, (numeric_limits<uint32_t>::max)());

				const auto* rate = clipValue.Find("playRate");
				const bool valid = Unsigned(clipValue, "startOffsetMs", clip.iStartOffsetMs) &&
								   Unsigned(clipValue, "sourceStartMs", clip.iSourceStartMs) &&
								   Unsigned(clipValue, "playMs", clip.iPlayMs) && clip.iPlayMs && rate &&
								   rate->Is_Number() && std::isfinite(rate->Get_Number()) &&
								   rate->Get_Number() >= .01 && rate->Get_Number() <= 16. &&
								   uint64_t(clip.iStartOffsetMs) + clip.iPlayMs <= stage.iDurationMs &&
								   !clip.strOccurrenceId.empty() && !clip.strRuntimeClip.empty() &&
								   CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(clip.strProfileId) ==
									   pattern.strActorProfileId &&
								   (clip.strEndPolicy == "EXACT" || clip.strEndPolicy == "HOLD_LAST_POSE" ||
									clip.strEndPolicy == "LOOP_TO_WINDOW");

				if (rate && rate->Is_Number())
				{
					clip.fPlayRate = static_cast<float>(rate->Get_Number());
				}

				if (!valid)
				{
					Problem(pattern.strLoadError, "Invalid saved clip: " + clip.strRuntimeClip + ".");
				}
			}
		}

		if (duration > MAX_TIME_MS)
		{
			Problem(pattern.strLoadError, "Pattern exceeds 600 seconds.");
		}

		if (const auto* occurrences = value.Find("presentationOccurrences"); occurrences && occurrences->Is_Array())
		{
			for (const auto& occurrenceValue : occurrences->Get_Array())
			{
				KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE occurrence;

				if (Text(occurrenceValue, "occurrenceId", occurrence.strOccurrenceId) &&
					!occurrence.strOccurrenceId.empty() &&
					Text(occurrenceValue, "resourceId", occurrence.strResourceId) &&
					(std::ranges::find(
						 staged.PresentationResources,
						 occurrence.strResourceId,
						 &KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::strResourceId) !=
					 staged.PresentationResources.end()))
				{
					pattern.PresentationOccurrences.push_back(std::move(occurrence));
				}
			}
		}
	}

	if (const auto* folders = root.Find("folders"); folders && folders->Is_Array())
	{
		for (const auto& value : folders->Get_Array())
		{
			auto& folder = staged.Folders.emplace_back();

			Text(value, "folderId", folder.strFolderId);
			Text(value, "gateId", folder.strGateId);
			Text(value, "displayName", folder.strDisplayName);

			if (folder.strFolderId.empty() || !CKoukuSaydonCompositionDocument::Is_KnownGate(folder.strGateId))
			{
				folder.strLoadError = "Invalid saved folder identity.";
			}
		}
	}

	for (auto& pattern : staged.Patterns)
	{
		// 판단 5. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (pattern.strFolderId.empty())
		{
			continue;
		}

		bool found = false;

		for (const auto& folder : staged.Folders)
		{
			if (folder.strFolderId == pattern.strFolderId && folder.strGateId == pattern.strGateId &&
				folder.strLoadError.empty())
			{
				found = true;
				break;
			}
		}

		if (!found)
		{
			Problem(pattern.strLoadError, "Saved parent is missing or belongs to another Gate.");
		}
	}

	if (const auto* bundles = root.Find("bundles"); bundles && bundles->Is_Array())
	{
		for (const auto& value : bundles->Get_Array())
		{
			auto& bundle = staged.Bundles.emplace_back();

			Text(value, "bundleId", bundle.strBundleId);
			Text(value, "gateId", bundle.strGateId);
			Text(value, "folderId", bundle.strFolderId);
			Text(value, "displayName", bundle.strDisplayName);
			Text(value, "authoringStatus", bundle.strAuthoringStatus);

			if (bundle.strBundleId.empty() || !CKoukuSaydonCompositionDocument::Is_KnownGate(bundle.strGateId))
			{
				bundle.strLoadError = "Invalid saved bundle identity.";
			}

			const auto* members = value.Find("members");

			if (!members || !members->Is_Array())
			{
				Problem(bundle.strLoadError, "Missing members array.");
				continue;
			}

			for (const auto& memberValue : members->Get_Array())
			{
				auto& member = bundle.Members.emplace_back();

				Text(memberValue, "memberId", member.strMemberId);
				Text(memberValue, "patternId", member.strPatternId);

				if (!Unsigned(memberValue, "startOffsetMs", member.iStartOffsetMs) || member.strMemberId.empty() ||
					member.strPatternId.empty())
				{
					Problem(bundle.strLoadError, "Invalid saved member identity or offset.");
				}
			}
		}
	}

	out = std::move(staged);

	return true;
}

NS_END

using namespace EffectCompositionModelPreviewPrivate;

// 대표 호출 위치 · Read_SavedPropContext
// staged의 값을 출력 참조 text로 옮긴다.
static bool Read_SavedPropText(string& text, string& status)
{
	const auto path = CKoukuSaydonCompositionDocument::Resolve_Path();

	return CKoukuSaydonCompositionDocument::Read_Source(path, text, status);
}

// 대표 호출 위치 · Read_SavedPropContext
// staged의 값을 출력 참조 document로 옮긴다.
static bool Parse_SavedPropDocument(const string& text, KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, string& status)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged;

	if (!CKoukuSaydonCompositionDocument::Parse_Text(text, staged, status))
	{
		status = "Saved WORLD prop context could not be read: " + status;
		return false;
	}

	document = std::move(staged);

	return true;
}

// 호출 위치 · CEffectCompositionModelPreview::Resolve_SourcePropPattern
// text를 JSON 값 root으로 해석한다. 결과의 "presentationResources", "patterns" 필드를 확인한다.
static bool Has_SourcePropCandidate(
	const string& text, const EFFECT_DOCUMENT_DESC& effect, bool& hasCandidate, string& status)
{
	DATA_JSON_VALUE root;

	if (!CDataJson::Parse(text, root, status))
	{
		return false;
	}

	if (!root.Is_Object())
	{
		status = "Source prop lookup requires a Composition object.";
		return false;
	}

	string schema;
	uint32_t version = 0u, revision = 0u, tickHz = 0u;
	const auto* resources = root.Find("presentationResources");
	const auto* patterns = root.Find("patterns");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 resources의 JSON 형식을 먼저 확인한다.
	if (!Text(root, "schema", schema) || schema != "lostark.kouku-saydon-composition" ||
		!Unsigned(root, "formatVersion", version, 3u) || version != 3u ||
		!Unsigned(root, "revision", revision, (numeric_limits<uint32_t>::max)() - 1u) || !revision ||
		!Unsigned(root, "fixedTickHz", tickHz, 30u) || tickHz != 30u || !resources || !resources->Is_Array() ||
		!patterns || !patterns->Is_Array() || patterns->Get_Array().size() > 4096u)
	{
		status = "Source prop lookup requires a valid v3 Composition header, presentationResources and patterns.";
		return false;
	}

	// Inspect only the saved join first. Unrelated authoring errors must not
	// make source-only Effect playback depend on the complete Composition.
	set<string> resourceIds;

	for (const auto& resource : resources->Get_Array())
	{
		string assetId, id, kind, resourceKind;

		// 판단 2. assetId와 effect.strEffectAssetId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (!Text(resource, "assetId", assetId) || assetId != effect.strEffectAssetId)
		{
			continue;
		}

		if (!Text(resource, "resourceId", id) || id.empty() || !Text(resource, "kind", kind) ||
			!Text(resource, "resourceKind", resourceKind))
		{
			status = "Source Effect resource identity is invalid: " + effect.strEffectAssetId;
			return false;
		}

		if (kind == "EFFECT" && (resourceKind == "V1_EFFECT" || resourceKind == "V1_ELEMENT"))
		{
			resourceIds.insert(id);
		}
	}

	const auto& source = *effect.SourceModelPreview;

	for (const auto& pattern : patterns->Get_Array())
	{
		string gate, actor, target;

		if (!Text(pattern, "gateId", gate) || gate != source.strGateId || !Text(pattern, "actorProfileId", actor) ||
			actor != source.strActorProfileId || !Text(pattern, "targetBossPlacementId", target) ||
			target != source.strTargetBossPlacementId)
		{
			continue;
		}

		const auto* occurrences = pattern.Find("presentationOccurrences");

		if (!occurrences || !occurrences->Is_Array())
		{
			continue;
		}

		bool usesEffect = false;

		for (const auto& row : occurrences->Get_Array())
		{
			string id;

			if (Text(row, "resourceId", id) && resourceIds.contains(id))
			{
				usesEffect = true;
				break;
			}
		}

		if (!usesEffect)
		{
			continue;
		}

		const auto* props = pattern.Find("worldOccurrences");

		// 판단 3. props의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!props)
		{
			continue;
		}

		if (!props->Is_Array())
		{
			status = "Source Effect Pattern worldOccurrences must be an array.";
			return false;
		}

		if (!props->Get_Array().empty())
		{
			hasCandidate = true;
			return true;
		}
	}

	hasCandidate = false;

	return true;
}

// 대표 호출 위치 · Read_SavedPropContext
// stagedSequences의 값을 출력 참조 sequences로 옮긴다.
static bool Load_SavedPropSequences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, shared_ptr<CWorldSequenceDocument>& sequences, string& status)
{
	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. level의 멤버 Get_CompositionWorldTargets에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!level)
	{
		status = "Enter the KoukuSaydon arena before previewing saved WORLD props.";
		return false;
	}

	const auto& area = document.strAreaId;

	if (!CWorldSequenceDocument::Is_ValidStableId(area) || area.find_first_of("/\\:") != string::npos)
	{
		status = "Saved WORLD prop Area ID is invalid.";
		return false;
	}

	const auto sequencesPath =
		CProjectDataRoot::Resolve(std::filesystem::path("Maps/Authoring") / area / (area + ".worldsequences.json"));
	WORLD_SEQUENCE_PLACEMENT_MAP placements;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;
	CWorldSequencePlayer::Collect_ValidationTargets(level->Get_CompositionWorldTargets(), placements, deploy);

	auto stagedSequences = std::make_shared<CWorldSequenceDocument>();

	if (!stagedSequences->Load(sequencesPath, area, placements, deploy, status))
	{
		status = "Saved WORLD prop definitions could not be admitted: " + status;
		return false;
	}

	sequences = std::move(stagedSequences);

	return true;
}

// 대표 호출 위치 · CEffectCompositionModelPreview::Select_SourceEffect
// staged의 값을 출력 참조 document로 옮긴다.
static bool Read_SavedPropContext(
	const string& patternId,
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	shared_ptr<CWorldSequenceDocument>& sequences,
	string& status)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged;
	string text;

	// 판단 1. std::ranges::find도 staged를 사용하므로 먼저 Parse_SavedPropDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_SavedPropText(text, status) || !Parse_SavedPropDocument(text, staged, status))
	{
		return false;
	}

	const auto selected =
		std::ranges::find(staged.Patterns, patternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	if (selected == staged.Patterns.end() || !selected->strLoadError.empty())
	{
		status = "Selected WORLD prop Pattern is missing or invalid: " + patternId;

		// 판단 2. selected가 staged.Patterns의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (selected != staged.Patterns.end())
		{
			status += "; " + selected->strLoadError;
		}

		return false;
	}

	if (selected->WorldOccurrences.empty())
	{
		status = "Selected Pattern has no saved WORLD props: " + patternId;
		return false;
	}

	if (!Load_SavedPropSequences(staged, sequences, status))
	{
		return false;
	}

	document = std::move(staged);

	return true;
}

// 대표 호출 위치 · CEffectCompositionModelPreview::Select_SourceEffect (props에 pattern.WorldOccurrences 전달)
// document.Worlds에서 strWorldId 값이 box.strWorldId와 일치하는 항목을 찾는다.
static vector<EFFECT_COMPOSITION_MODEL_PROP> Prop_Views(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE>& props,
	const CWorldSequenceDocument& sequences)
{
	vector<EFFECT_COMPOSITION_MODEL_PROP> result;

	// 판단 1. result에 넣을 값은 props의 각 항목에서 가져온다.
	for (const auto& box : props)
	{
		const auto world =
			std::ranges::find(document.Worlds, box.strWorldId, &KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);
		const auto* instance = sequences.Find_Instance(world->strSequenceInstanceId);
		const auto* object = sequences.Find_ObjectResource(instance->bindings.front().targetId);
		result.push_back(
			{box.strOccurrenceId,
			 box.strWorldId,
			 instance->instanceId,
			 world->strDisplayName,
			 object->anchorBone,
			 box.iStartMs,
			 box.iDurationMs});
	}

	return result;
}

// 대표 호출 위치 · CEffectCompositionModelPreview::Stage_ActorWorldProps
// staged의 값을 출력 참조 props로 옮긴다.
static bool Collect_ActorWorldProps(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const CWorldSequenceDocument& sequences,
	vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE>& props,
	string& status)
{
	vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE> staged;

	// 판단 1. staged에 넣을 값은 pattern.WorldOccurrences의 각 항목에서 가져온다.
	for (const auto& box : pattern.WorldOccurrences)
	{
		const auto world =
			std::ranges::find(document.Worlds, box.strWorldId, &KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);

		// 판단 1-1. document.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (world == document.Worlds.end())
		{
			status = "Model-reference WORLD resource is missing: " + box.strWorldId;
			return false;
		}

		const auto* instance = sequences.Find_Instance(world->strSequenceInstanceId);

		// 판단 1-2. instance의 멤버 templateId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!instance)
		{
			status = "Model-reference WORLD instance is missing: " + world->strSequenceInstanceId;
			return false;
		}

		const auto* motion = sequences.Find_Template(instance->templateId);

		if (!motion)
		{
			status = "Model-reference WORLD motion is missing: " + instance->templateId;
			return false;
		}

		if (!instance->enabled || instance->anchorKind != "BOSS" || instance->bindings.size() != 1u ||
			instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT || !instance->nextMotionId.empty() ||
			!motion->effectTracks.empty() || motion->objectMotion.EmissionCount() != 1u)
		{
			continue;
		}

		const auto* object = sequences.Find_ObjectResource(instance->bindings.front().targetId);

		if (!object)
		{
			status = "Model-reference WORLD object is missing: " + instance->bindings.front().targetId;
			return false;
		}

		// 판단 1-3. object->anchorBossArchetypeId와 CKoukuSaydonCompositionDocument가 일치하는 항목만 대상으로 삼기 위해 나머지는
		// 이번 순회에서 건너뛴다.
		if (object->anchorKind != "BOSS" || object->anchorBone.empty() ||
			object->anchorBossArchetypeId !=
				CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(pattern.strTargetBossPlacementId))
		{
			continue;
		}

		staged.push_back(box);
	}

	props = std::move(staged);
	status.clear();

	return true;
}

NS_BEGIN(Client)

// 편집 문서에서 오류가 있는 행은 저장된 모델 참조만 다시 읽는 경로로 넘긴다.
template <class Row> static bool Has_LoadError(const vector<Row>& rows)
{
	// 판단 1. rows의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& row : rows)
	{
		if (!row.strLoadError.empty())
		{
			return true;
		}
	}

	return false;
}

void CEffectCompositionModelPreview::Set_Player(CKoukuSaydonPresentationPlayer* player)
{
	if (player == m_Player)
	{
		return;
	}

	Stop();
	m_Player = player;
}

// staged의 내용을 m_Document로 이동해 보관한다. Read_ModelProjection에 bytes, staged, status를 인자로 전달한다.
bool CEffectCompositionModelPreview::Reload()
{
	const auto path = CKoukuSaydonCompositionDocument::Resolve_Path();
	string bytes;

	if (!CKoukuSaydonCompositionDocument::Read_Source(path, bytes, m_Status))
	{
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged;
	string status;
	const bool projected = !CKoukuSaydonCompositionDocument::Parse_Text(bytes, staged, status) ||
						   Has_LoadError(staged.Patterns) || Has_LoadError(staged.Bundles) ||
						   Has_LoadError(staged.Folders);

	if (projected)
	{
		const string authoringStatus = status;

		if (!Read_ModelProjection(bytes, staged, status))
		{
			m_Status = "Model reference read failed; previous rows preserved: " + status;
			return false;
		}

		status = "Read-only model projection; unrelated authoring validation is excluded. " + authoringStatus;
	}

	Stop();
	m_Document = std::move(staged);
	m_ReferenceWorldSequences.reset();
	m_Props.clear();
	m_Loaded = true;
	Build_Rows();
	m_Status = "Saved Composition rev " + std::to_string(m_Document.iRevision) + ": " +
			   std::to_string(m_Document.Patterns.size()) + " patterns. " +
			   (projected ? status : "Model rows do not require Product publish.");

	return true;
}

// CEffectDocumentCodec::Validate(effect, m_Status) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_Document로 이동해 보관한다. 입력 effect와 m_Status를 CEffectDocumentCodec::Validate에 전달한다.
bool CEffectCompositionModelPreview::Select_SourceEffect(
	const EFFECT_DOCUMENT_DESC& effect, const string& worldContextPatternId)
{
	if (!effect.SourceModelPreview)
	{
		m_Status = "This Effect has no saved source model preview.";
		return false;
	}

	const auto& source = *effect.SourceModelPreview;

	if (!CEffectDocumentCodec::Validate(effect, m_Status))
	{
		return false;
	}

	if (!CKoukuSaydonCompositionDocument::Is_KnownGate(source.strGateId) ||
		CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(source.strTargetBossPlacementId) !=
			source.strActorProfileId ||
		CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(source.strGateId, source.strActorProfileId) !=
			source.strTargetBossPlacementId)
	{
		m_Status = "Source model preview actor and Gate do not match their saved placement.";
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged;
	staged.iRevision = 1u;
	// The saved source actor belongs to the validated Kouku arena contract.
	// Standalone Effects have no WORLD prop document to supply this Area.
	staged.strAreaId = "LV_LUT_MIDNIGHTC_ED";
	KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
	pattern.strPatternId = "effect.model." + effect.strEffectAssetId;
	pattern.strDisplayName = effect.strDisplayName;
	pattern.strGateId = source.strGateId;
	pattern.strActorProfileId = source.strActorProfileId;
	pattern.strTargetBossPlacementId = source.strTargetBossPlacementId;
	KOUKU_SAYDON_COMPOSITION_STAGE stage;
	stage.strStageId = "source.animation";

	// 판단 1. stage.AnimationOccurrences에 넣을 값은 source.Animations의 각 항목에서 가져온다.
	for (const auto& animation : source.Animations)
	{
		KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE clip;
		clip.strOccurrenceId = "source.animation." + std::to_string(stage.AnimationOccurrences.size());
		clip.strRuntimeClip = animation.strRuntimeClip;
		clip.strProfileId = source.strActorProfileId;
		clip.iStartOffsetMs = animation.iStartOffsetMs;
		clip.iSourceStartMs = animation.iSourceStartMs;
		clip.iPlayMs = animation.iPlayMs;
		clip.fPlayRate = animation.fPlayRate;
		clip.strEndPolicy = animation.strEndPolicy;
		stage.iDurationMs = (std::max)(stage.iDurationMs, clip.iStartOffsetMs + clip.iPlayMs);
		stage.AnimationOccurrences.push_back(std::move(clip));
	}

	pattern.Stages.push_back(std::move(stage));
	shared_ptr<CWorldSequenceDocument> propSequences;
	vector<EFFECT_COMPOSITION_MODEL_PROP> propViews;

	if (!worldContextPatternId.empty())
	{
		KOUKU_SAYDON_COMPOSITION_DOCUMENT context;

		// 판단 2. Stage_ActorWorldProps도 propSequences를 사용하므로 먼저 Read_SavedPropContext의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!Read_SavedPropContext(worldContextPatternId, context, propSequences, m_Status))
		{
			return false;
		}

		const auto selected =
			std::ranges::find(context.Patterns, worldContextPatternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

		if (selected->strActorProfileId != source.strActorProfileId ||
			selected->strTargetBossPlacementId != source.strTargetBossPlacementId)
		{
			m_Status = "Selected WORLD prop Pattern must match this Effect's source actor: " + worldContextPatternId;
			return false;
		}

		if (!Stage_ActorWorldProps(context, *selected, *propSequences, pattern.WorldOccurrences, m_Status))
		{
			return false;
		}

		propViews = Prop_Views(context, pattern.WorldOccurrences, *propSequences);
		staged.strAreaId = context.strAreaId;
		staged.Worlds = std::move(context.Worlds);
	}

	const auto selected = pattern.strPatternId;
	staged.Patterns.push_back(std::move(pattern));
	Stop();
	m_Document = std::move(staged);
	m_SelectedId = selected;
	m_IsBundle = false;
	m_Loaded = true;
	m_ReferenceWorldSequences = std::move(propSequences);
	m_Props = std::move(propViews);
	Build_Rows();
	m_Status = "Loaded this Effect's source model and animation windows.";

	if (m_ReferenceWorldSequences)
	{
		m_Status += " Saved WORLD prop context: " + worldContextPatternId;
	}

	return true;
}

bool CEffectCompositionModelPreview::Resolve_SourcePropPattern(
	const EFFECT_DOCUMENT_DESC& effect, string& patternId, string& status)
{
	if (!effect.SourceModelPreview)
	{
		patternId.clear();
		status.clear();
		return true;
	}

	const auto& source = *effect.SourceModelPreview;
	string text;
	bool hasCandidate = false;

	// 판단 1. Parse_SavedPropDocument도 text를 사용하므로 먼저 Read_SavedPropText의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_SavedPropText(text, status) || !Has_SourcePropCandidate(text, effect, hasCandidate, status))
	{
		return false;
	}

	if (!hasCandidate)
	{
		patternId.clear();
		status.clear();
		return true;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT document;

	if (!Parse_SavedPropDocument(text, document, status))
	{
		return false;
	}

	set<string> resources;

	for (const auto& resource : document.PresentationResources)
	{
		if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
			resource.strAssetId == effect.strEffectAssetId &&
			(resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT"))
		{
			resources.insert(resource.strResourceId);
		}
	}

	vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*> candidates;

	// 판단 2. candidates에 넣을 값은 document.Patterns의 각 항목에서 가져온다.
	for (const auto& pattern : document.Patterns)
	{
		// 판단 2-1. 이번 순회의 ID 기준은 source이다. pattern.strGateId 값이 다르면 이 항목을 건너뛴다.
		if (pattern.strGateId != source.strGateId || pattern.strActorProfileId != source.strActorProfileId ||
			pattern.strTargetBossPlacementId != source.strTargetBossPlacementId || pattern.WorldOccurrences.empty())
		{
			continue;
		}

		bool linked = false;

		for (const auto& occurrence : pattern.PresentationOccurrences)
		{
			if (resources.contains(occurrence.strResourceId))
			{
				linked = true;
				break;
			}
		}

		if (!linked)
		{
			continue;
		}

		if (!pattern.strLoadError.empty())
		{
			status = "Saved source prop Pattern is invalid: " + pattern.strPatternId + "; " + pattern.strLoadError;
			return false;
		}

		candidates.push_back(&pattern);
	}

	// 판단 3. candidates에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (candidates.empty())
	{
		patternId.clear();
		status.clear();
		return true;
	}

	// Unplaced source Effects do not depend on an active arena or WORLD data.
	// A candidate's saved references must be admitted before it can be chosen.
	shared_ptr<CWorldSequenceDocument> sequences;

	if (!Load_SavedPropSequences(document, sequences, status))
	{
		return false;
	}

	string selected;

	for (const auto* candidate : candidates)
	{
		vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE> props;

		if (!Collect_ActorWorldProps(document, *candidate, *sequences, props, status))
		{
			return false;
		}

		if (props.empty())
		{
			continue;
		}

		if (!selected.empty())
		{
			status =
				"This Effect has multiple saved prop Patterns (" + selected + ", " + candidate->strPatternId +
				"). In Model View, choose one KoukuSaydon Pattern and enable Use selected Pattern props before Play All or Play Group.";
			return false;
		}

		selected = candidate->strPatternId;
	}

	patternId = std::move(selected);
	status.clear();

	return true;
}

// Read_SavedPropContext(patternId, context, sequences, m_Status) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_Document로 이동해 보관한다. 입력 patternId와 context, sequences를 Read_SavedPropContext에 전달한다.
bool CEffectCompositionModelPreview::Select_WorldEffectContext(const string& patternId)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT context;
	shared_ptr<CWorldSequenceDocument> sequences;

	// 판단 1. Stage_ActorWorldProps도 sequences를 사용하므로 먼저 Read_SavedPropContext의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Read_SavedPropContext(patternId, context, sequences, m_Status))
	{
		return false;
	}

	const auto selected =
		std::ranges::find(context.Patterns, patternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
	auto pattern = *selected;

	if (!Stage_ActorWorldProps(context, *selected, *sequences, pattern.WorldOccurrences, m_Status))
	{
		return false;
	}

	auto props = Prop_Views(context, pattern.WorldOccurrences, *sequences);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged;
	staged.iRevision = context.iRevision;
	staged.strAreaId = context.strAreaId;
	staged.Worlds = std::move(context.Worlds);
	pattern.LogicOccurrences.clear();
	pattern.SummonOccurrences.clear();
	pattern.SceneProfileOccurrences.clear();
	pattern.PresentationOccurrences.clear();
	staged.Patterns.push_back(std::move(pattern));
	Stop();
	m_Document = std::move(staged);
	m_SelectedId = patternId;
	m_IsBundle = false;
	m_Loaded = true;
	m_ReferenceWorldSequences = std::move(sequences);
	m_Props = std::move(props);
	Build_Rows();
	m_Status = "Loaded saved actor, animation and Object anchors: " + patternId;

	return true;
}

// m_Actors.front().memberId, occurrenceId, out를 m_Player->Resolve_ModelReferenceWorldPivot에 넘긴다.  m_Props의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
bool CEffectCompositionModelPreview::Resolve_WorldPropPivot(const string& occurrenceId, float4x4_t& out) const
{
	if (!Is_Active() || m_Actors.size() != 1u || !m_ReferenceWorldSequences ||
		(std::ranges::find(m_Props, occurrenceId, &EFFECT_COMPOSITION_MODEL_PROP::occurrenceId) == m_Props.end()))
	{
		return false;
	}

	return m_Player->Resolve_ModelReferenceWorldPivot(m_Actors.front().memberId, occurrenceId, out);
}

bool CEffectCompositionModelPreview::Stage_ActorWorldProps(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const CWorldSequenceDocument& sequences,
	vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE>& props,
	string& status)
{
	vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE> staged;

	if (!Collect_ActorWorldProps(document, pattern, sequences, staged, status))
	{
		return false;
	}

	if (staged.empty())
	{
		status = "Selected Pattern has no supported actor-bound WORLD props: " + pattern.strPatternId;
		return false;
	}

	props = std::move(staged);

	return true;
}

// patternId 값을 m_SelectedId에 기록한다.
bool CEffectCompositionModelPreview::Select_Pattern(const string& patternId)
{
	if ((std::ranges::find(m_Document.Patterns, patternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId) ==
		 m_Document.Patterns.end()))
	{
		m_Status = "Saved Pattern is missing; previous selection preserved.";
		return false;
	}

	Stop();
	m_ReferenceWorldSequences.reset();
	m_Props.clear();
	m_SelectedId = patternId;
	m_IsBundle = false;
	Build_Rows();

	return true;
}

// bundleId 값을 m_SelectedId에 기록한다.
bool CEffectCompositionModelPreview::Select_Bundle(const string& bundleId)
{
	if ((std::ranges::find(m_Document.Bundles, bundleId, &KOUKU_SAYDON_COMPOSITION_BUNDLE::strBundleId) ==
		 m_Document.Bundles.end()))
	{
		m_Status = "Saved Bundle is missing; previous selection preserved.";
		return false;
	}

	Stop();
	m_ReferenceWorldSequences.reset();
	m_Props.clear();
	m_SelectedId = bundleId;
	m_IsBundle = true;
	Build_Rows();

	return true;
}

// m_Props, m_SelectedId를 비우고 m_IsBundle 값을 false로 되돌린다.
void CEffectCompositionModelPreview::Clear_Selection()
{
	Stop();
	m_ReferenceWorldSequences.reset();
	m_Props.clear();
	m_SelectedId.clear();
	m_IsBundle = false;
	Build_Rows();
	m_Status = "No model reference. Effect editing and playback remain independent.";
}

// 직접 호출 · CEffectAuthoringSequencer::Begin_Model(EffectPreviewPlayback.cpp)
// m_Player의 Preview_Generation 결과를 m_PreviewGeneration에 기록한다.
bool CEffectCompositionModelPreview::Begin(const uint32_t clockMs, const bool paused)
{
	// 판단 1. m_Player의 멤버 Begin_ModelReferencePreview에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Player || m_SelectedId.empty())
	{
		m_Status = "Select a saved Pattern/Bundle and enter the KoukuSaydon arena for model preview.";
		return false;
	}

	if (!m_Player->Begin_ModelReferencePreview(
			m_Document,
			m_SelectedId,
			m_IsBundle,
			clockMs,
			paused,
			m_Status,
			m_ReferenceWorldSequences.get()))
	{
		return false;
	}

	m_PreviewGeneration = m_Player->Preview_Generation();

	return true;
}

// 직접 호출 · CEffectAuthoringSequencer::Sample_Model(EffectPreviewPlayback.cpp)
// Is_Active 검사를 통과하지 못한 경우 false를 반환한다. 입력 clockMs와 paused를 m_Player->Sample_ModelReferencePreview에 전달한다.
bool CEffectCompositionModelPreview::Sample(const uint32_t clockMs, const bool paused)
{
	if (!Is_Active())
	{
		return false;
	}

	m_Player->Sample_ModelReferencePreview(clockMs, paused);

	if (!Is_Active())
	{
		m_Status = m_Player->Status();
		return false;
	}

	return true;
}

// Is_Active 검사를 통과하지 못한 경우 또는 m_Actors.size() 값이 1u와 다른 경우 false를 반환한다.
bool CEffectCompositionModelPreview::Place_Root(const float4x4_t& root)
{
	if (!Is_Active() || m_Actors.size() != 1u)
	{
		return false;
	}

	if (m_Player->Place_ModelReferenceRoot(root))
	{
		return true;
	}

	m_Status = m_Player->Status();

	return false;
}

// m_PreviewGeneration를 0u로 되돌린다.
void CEffectCompositionModelPreview::Stop()
{
	if (Is_Active())
	{
		m_Player->Stop_Preview();
	}

	m_PreviewGeneration = 0u;
}

// 재생기가 기록된 미리보기 세대와 일치하고 모델 참조 미리보기를 실제 재생 중일 때만 이 세션이 활성이라고 판단한다.
bool CEffectCompositionModelPreview::Is_Active() const
{
	return m_Player && m_PreviewGeneration && m_Player->Preview_Generation() == m_PreviewGeneration &&
		   !m_Player->Preview_IsServerClock() && m_Player->Preview_IsModelReference() && m_Player->Preview_Playing();
}

// 입력 memberId와 target, view를 m_Player->Resolve_ModelReferenceTarget에 전달한다.
bool CEffectCompositionModelPreview::Resolve_Target(
	const string& memberId, EFFECT_V2_TARGET& target, EFFECT_V2_TARGET_VIEW& view) const
{
	return Is_Active() && m_Player->Resolve_ModelReferenceTarget(memberId, target, view);
}

// m_SelectedId가 비어 있는 경우 이 단계에서 반환한다. m_Actors에 보관한 항목을 비운다. Append_Actor에 m_SelectedId, 0u를 인자로 전달한다.
void CEffectCompositionModelPreview::Build_Rows()
{
	m_Actors.clear();
	m_Rows.clear();
	m_DurationMs = 0u;
	m_Status.clear();

	if (m_SelectedId.empty())
	{
		return;
	}

	if (m_IsBundle)
	{
		const auto bundle =
			std::ranges::find(m_Document.Bundles, m_SelectedId, &KOUKU_SAYDON_COMPOSITION_BUNDLE::strBundleId);

		if (bundle == m_Document.Bundles.end())
		{
			m_Status = "Selected saved Bundle was removed.";
			return;
		}

		for (const auto& member : bundle->Members)
		{
			Append_Actor(member.strPatternId, member.strMemberId, member.iStartOffsetMs);
		}

		m_Status = bundle->strLoadError;
	}
	else
	{
		Append_Actor(m_SelectedId, m_SelectedId, 0u);
	}

	std::ranges::stable_sort(m_Rows, {}, &EFFECT_COMPOSITION_MODEL_CLIP::startMs);

	if (m_Status.empty())
	{
		m_Status =
			m_Rows.empty()
				? "No saved animation clips in this selection."
				: "Read-only saved animation reference. Arena preview stays at the authored spawn; it does not reproduce Server movement.";
	}
}

// 호출 위치 · CEffectCompositionModelPreview::Build_Rows
// 배우 목록 끝에 새 항목을 추가해 멤버 ID와 이 배우의 미리보기 상태를 같은 항목에 보관한다.
void CEffectCompositionModelPreview::Append_Actor(
	const string& patternId, const string& memberId, const uint32_t offsetMs)
{
	const auto found =
		std::ranges::find(m_Document.Patterns, patternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
	const auto* pattern = found == m_Document.Patterns.end() ? nullptr : &*found;
	auto& actor = m_Actors.emplace_back();
	actor.memberId = memberId;
	actor.patternId = patternId;
	actor.authoredOffsetMs = offsetMs;

	const auto ticks = (uint64_t(offsetMs) * 30u + 999u) / 1000u;
	actor.effectiveOffsetMs = double(ticks) * 1000.0 / 30.0;

	// 판단 1. pattern의 멤버 strDisplayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pattern)
	{
		actor.status = "Missing saved Pattern: " + patternId;
		return;
	}

	actor.displayName = pattern->strDisplayName;
	actor.actorProfileId = pattern->strActorProfileId;
	actor.targetPlacementId = pattern->strTargetBossPlacementId;
	actor.status = pattern->strLoadError;
	uint64_t stageStart = 0u;
	const auto firstRow = m_Rows.size();

	// 판단 2. m_Rows에 넣을 값은 pattern->Stages의 각 항목에서 가져온다.
	for (const auto& stage : pattern->Stages)
	{
		// 판단 2-1. m_Rows에 넣을 값은 stage.AnimationOccurrences의 각 항목에서 가져온다.
		for (const auto& clip : stage.AnimationOccurrences)
		{
			auto& row = m_Rows.emplace_back();
			row.memberId = memberId;
			row.patternId = patternId;
			row.stageId = stage.strStageId;
			row.occurrenceId = clip.strOccurrenceId;
			row.runtimeClip = clip.strRuntimeClip;
			row.profileId = clip.strProfileId;
			row.endPolicy = clip.strEndPolicy;
			row.startMs = actor.effectiveOffsetMs + double(stageStart) + clip.iStartOffsetMs;
			row.durationMs = clip.iPlayMs;
			row.sourceStartMs = clip.iSourceStartMs;
			row.playRate = clip.fPlayRate;
			row.status = actor.status;

			// 판단 2-1-1. clip.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (clip.strRuntimeClip.empty() || !clip.iPlayMs || !std::isfinite(clip.fPlayRate) || clip.fPlayRate <= 0.f)
			{
				Problem(row.status, "Missing clip or invalid timing.");
			}
		}

		stageStart += stage.iDurationMs;
	}

	if (m_Rows.size() == firstRow)
	{
		Problem(actor.status, "Empty model timeline (saved DRAFT may have no clips).");
	}

	const double end = actor.effectiveOffsetMs + double(stageStart);

	m_DurationMs = (std::max)(m_DurationMs, static_cast<uint32_t>((std::min)(std::ceil(end), double(MAX_TIME_MS))));
}

NS_END
