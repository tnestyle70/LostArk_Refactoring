// 통합 Resources에서 표시하는 실물·게시 목록을 한 번 읽는다. 편집 초안의 배치와 저장은 문서가 맡는다.
#include "CompositionResourceInventory.h"
#include "Client_StdDefines.h"
#include "Animation_Tool.h"
#include "Loading_EffectCatalog.h"
#include "EffectV2_Catalog.h"
#include "KoukuSaydonActionWorkbench.h"
#include "Level_KoukuSaydonArena.h"
#include "LightResourceCatalog.h"
#include "RenderingProfileService.h"
#include "RuntimeAssetRoot.h"
#include "SequencerAnimationBrowser.h"
#include <cctype>

NS_BEGIN(Client::CompositionResourceInventory)

// V1·V2 정의, 음원 파일, 현재 아레나의 shot, Area 조명과 프로필은 각각의 소유자에서 읽는다.
// 문서의 Scene Profile 참조를 먼저 보호한 뒤 두 창이 사용할 통합 목록을 교체한다.
void Refresh_Presentation(
	CKoukuCompositionWorkbench& workbench, CRenderingProfileService& profiles, CLightResourceCatalog& lights)
{
	using Kind = KOUKU_SAYDON_PRESENTATION_KIND;
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> rows;
	string status;
	vector<EFFECT_V2_RESOURCE_SUMMARY> effectRows;

	if (CEffectV2Catalog::Get().Read_Inventory(effectRows, status))
	{
		// 판단 1. rows에 넣을 값은 effectRows의 각 항목에서 가져온다.
		for (const auto& effect : effectRows)
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE row;
			row.strResourceId = row.strAssetId = effect.strResourceId;
			row.strDisplayName = effect.strDisplayName.empty() ? effect.strResourceId : effect.strDisplayName;
			row.eKind = Kind::EFFECT;
			row.strResourceKind = effect.eKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "GROUP" : "LEAF";
			row.iDurationMs = effect.iDurationMs;
			rows.push_back(std::move(row));
		}
	}

	for (const auto& id : CEffectCatalog::Get_EffectAssetIds())
	{
		if (!CEffectCatalog::Is_DirectAuthoredDocument(id))
		{
			continue;
		}

		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE row;
		row.strResourceId = "v1:" + id;
		row.strAssetId = id;
		row.strDisplayName = id;
		row.eKind = Kind::EFFECT;
		row.strResourceKind = "V1_EFFECT";
		row.iDurationMs = 3000u;
		rows.push_back(std::move(row));
	}

	// 명시적인 새로고침 때 실제 Sound 파일 목록을 한 번 수집한다. 재생 시에는
	// 기존 오디오 소유자가 각 Resources 상대 ID를 해석하므로 별도 재생 경로를 만들지 않는다.
	error_code ec;
	const auto root = CRuntimeAssetRoot::Get_ResourceRoot();
	const auto sounds = CRuntimeAssetRoot::Resolve(L"Sound");

	if (!sounds.empty())
	{
		for (std::filesystem::recursive_directory_iterator
				 it(sounds, std::filesystem::directory_options::skip_permission_denied, ec),
			 end;
			 !ec && it != end;
			 it.increment(ec))
		{
			if (!it->is_regular_file(ec))
			{
				continue;
			}

			auto extension = it->path().extension().string();

			for (char& letter : extension)
			{
				letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
			}

			if (extension != ".wav" && extension != ".ogg" && extension != ".mp3")
			{
				continue;
			}

			const auto id = it->path().lexically_relative(root).generic_string();

			if (CRuntimeAssetRoot::Resolve(id).empty())
			{
				continue;
			}

			KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE row;
			row.strResourceId = row.strAssetId = id;
			row.strDisplayName = id;
			row.eKind = Kind::SOUND;
			row.iDurationMs = 3000u;
			rows.push_back(std::move(row));
		}
	}

	if (ec)
	{
		status += " Sound inventory: " + ec.message();
	}

	if (const auto* arena = CLevel_KoukuSaydonArena::Get_Active())
	{
		for (const auto& shot : arena->Get_CameraShots())
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE row;
			row.strResourceId = row.strAssetId = shot.strShotId;
			row.strDisplayName = shot.strDisplayName.empty() ? shot.strShotId : shot.strDisplayName;
			row.eKind = Kind::CAMERA;
			row.iDurationMs =
				shot.hasCameraTrack ? shot.CameraTrack.iDurationMs : shot.iBlendInMs + shot.iDefaultHoldMs;
			rows.push_back(std::move(row));
		}
	}

	auto profileIds = profiles.Collect_ProfileIds();
	string lightStatus;
	(void)lights.Refresh_MapResources("LV_LUT_MIDNIGHTC_ED", lightStatus);

	if (!lightStatus.empty())
	{
		if (!status.empty())
		{
			status += "\n";
		}

		status += lightStatus;
	}

	for (const auto& light : lights.Get_Resources())
	{
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE row;
		row.strResourceId = row.strAssetId = light.strLightResourceId;
		row.strDisplayName = light.strDisplayName;
		row.eKind = Kind::LIGHT;
		row.strResourceKind.clear();
		row.iDurationMs = 3000u;
		row.strDefaultAnchorKind = light.strDefaultAnchorKind;
		rows.push_back(std::move(row));
	}

	vector<string> protectedProfiles;

	for (const auto workspace : {KOUKU_COMPOSITION_WORKSPACE::PATTERN, KOUKU_COMPOSITION_WORKSPACE::SEQUENCE})
	{
		if (const auto* document = workbench.Find_Document(workspace))
		{
			for (const auto& scene : document->Get_Composition().SceneProfiles)
			{
				protectedProfiles.push_back(scene.strRenderingProfileId);
			}
		}
	}

	profiles.Protect_ProfileIds(protectedProfiles);
	workbench.Set_PresentationResources(std::move(rows), std::move(status), std::move(profileIds));
}

// 발탄의 저장 Sequence는 원본 clip 이름과 편집한 재생 구간을 가진다. 원본 clip의 첫 행을 색인해
// 같은 clip이 여러 Sequence에 있어도 전체 모델 목록을 매번 순회하지 않는다.
void Refresh_Animations(
	CAnimation_Tool& animation, CKoukuCompositionWorkbench& workbench, CSequencerAnimationBrowser* browser)
{
	vector<COMPOSITION_ANIMATION_RESOURCE> resources;
	string clipStatus, sequenceStatus;
	(void)animation.Read_CompositionAnimationResources(resources, clipStatus);

	vector<CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW> sequences;
	vector<COMPOSITION_ANIMATION_SEQUENCE_RESOURCE> sequenceResources;
	const bool loaded = animation.Get_ValtanCompositionSequences(sequences, sequenceStatus);

	if (loaded && !sequences.empty())
	{
		unordered_map<string_view, const COMPOSITION_ANIMATION_RESOURCE*> valtanClips;

		for (const auto& row : resources)
		{
			if (row.strTargetAssetName == "Valtan")
			{
				valtanClips.try_emplace(row.strRuntimeClip, &row);
			}
		}

		sequenceResources.reserve(sequences.size());

		// 판단 1. entry.Clips에 넣을 값은 sequences의 각 항목에서 가져온다.
		for (const auto& sequence : sequences)
		{
			COMPOSITION_ANIMATION_SEQUENCE_RESOURCE entry;
			entry.strStableId = sequence.strStableId;
			entry.strDisplayName = sequence.strDisplayName;
			entry.strProfileId = entry.strTargetAssetName = "Valtan";
			entry.Clips.reserve(sequence.Clips.size());

			// 판단 1-1. entry.Clips에 넣을 값은 sequence.Clips의 각 항목에서 가져온다.
			for (const auto& clip : sequence.Clips)
			{
				COMPOSITION_ANIMATION_RESOURCE row;

				if (const auto found = valtanClips.find(clip.strClipName); found != valtanClips.end())
				{
					row = *found->second;
				}

				const auto nativeDurationMs = row.iDurationMs;
				row.strTargetAssetName = row.strProfileId = "Valtan";
				row.strRuntimeClip = clip.strClipName;

				if (!clip.bUsesNativeDuration && clip.iDurationMs > 0u)
				{
					row.iDurationMs = clip.iDurationMs;
				}

				if (nativeDurationMs > 0u && row.iDurationMs > nativeDurationMs)
				{
					row.strEndPolicy =
						clip.strClipName.find("_loop") != string::npos ? "LOOP_TO_WINDOW" : "HOLD_LAST_POSE";
				}

				entry.Clips.push_back(std::move(row));
			}

			sequenceResources.push_back(std::move(entry));
		}
	}

	const bool clipsReplaced = !resources.empty();
	workbench.Set_AnimationResources(
		std::move(resources),
		std::move(clipStatus),
		std::move(sequenceResources),
		std::move(sequenceStatus),
		loaded);

	if (browser)
	{
		browser->Refresh_AnimationResourceView(clipsReplaced, workbench.Resources().ModelStatus);
	}
}

NS_END
