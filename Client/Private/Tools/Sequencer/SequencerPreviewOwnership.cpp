// Object 편집 목록을 월드 문서에서 구성하고 선택한 세션의 미리보기를 연결한다.
#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "ClientPresentationResources.h"
#include "imgui.h"
#include "DevTool_Manager.h"
#include "EffectAuthoringSequencer.h"
#include "ActionWorkbenchSessions.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_KoukuSaydonArena.h"
#include "WorldSequenceDocument.h"
#include "WorldSequencePlayer.h"
#include "WorldObjectTool.h"
#include "Animation_Tool.h"
#include "EffectRecoveryCamera.h"
#include "SequencerTool.h"

NS_BEGIN(Client)

void CDevTool_Manager::Refresh_WorldObjectResources()
{
	if (!m_ActionWorkbenches.KoukuPattern() && !m_ActionWorkbenches.Sequence())
	{
		return;
	}

	auto& workbench = m_ActionWorkbenches.CompositionWorkbench();
	const auto* level = CLevel_KoukuSaydonArena::Get_Active();
	const CWorldSequenceDocument* document =
		m_pWorldObjectTool ? m_pWorldObjectTool->Get_AuthoringDraftDocument() : nullptr;
	const uint64_t generation = document ? m_pWorldObjectTool->Get_SavedGeneration() : 0;

	if (!document && level)
	{
		document = &level->Get_WorldSequenceDocument();
	}

	const uint32_t revision = document ? document->Get_Revision() : 0;

	// 판단 1. 캐시는 문서 주소만 비교하지 않고 저장 세대와 revision도 함께 비교한다. 주소가 같아도 저장 세대나 revision이 달라지면 Resources 표시 자료를 다시 만든다.
	if (!m_WorldObjectCatalogSource.Update_IfChanged(document, generation, revision))
	{
		return;
	}

	vector<KOUKU_WORLD_SEQUENCE_RESOURCE> resources;

	if (document)
	{
		// 판단 2. Logic 대상 선택에는 모든 상태를 남기고 Resources 목록에는 부모별로 한 번만 표시한다.
		for (const auto& instance : document->Get_Instances())
		{
			const auto* sequence = document->Find_Template(instance.templateId);

			// 판단 2-1. sequence의 멤버 displayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!sequence)
			{
				continue;
			}

			KOUKU_WORLD_SEQUENCE_RESOURCE row;
			row.strInstanceId = instance.instanceId;
			row.strDisplayName = sequence->displayName;
			row.bEnabled = instance.enabled;
			row.strAnchorKind = instance.anchorKind;
			row.SavedPosition = {instance.position.x, instance.position.y, instance.position.z};

			const WORLD_SEQUENCE_OBJECT_RESOURCE* owner = nullptr;

			if (instance.bindings.size() == 1u &&
				instance.bindings.front().targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				owner = document->Find_ObjectResource(instance.bindings.front().targetId);
			}

			if (!owner)
			{
				for (const auto& object : document->Get_ObjectResources())
				{
					if (object.sequenceInstanceId == instance.instanceId)
					{
						owner = &object;
						break;
					}
				}
			}

			if (owner)
			{
				row.strObjectResourceId = owner->objectId;
				row.strObjectDisplayName = owner->displayName;
				row.strModelAssetId = owner->modelAssetId;
				row.bDefaultMotion = owner->defaultMotionInstanceId == instance.instanceId;
				row.bUntilDestroyed = owner->combatBody && owner->combatBody->lifetimePolicy == "UNTIL_DESTROYED";
				row.iMaximumHp = owner->combatBody ? owner->combatBody->maxHp : 0u;
				row.bSupportsPlacement = owner->sequenceInstanceId.empty() &&
										 instance.anchorKind == owner->anchorKind &&
										 (instance.anchorKind == "WORLD" || instance.anchorKind == "BOSS" ||
										  instance.anchorKind == "PLAYER");
			}

			// 판단 2-2. row.AnimationClips에 넣을 값은 sequence->animationTracks의 각 항목에서 가져온다.
			for (const auto& animation : sequence->animationTracks)
			{
				row.AnimationClips.push_back(animation.clipName);
				uint32_t endMs = sequence->durationMs;

				for (const auto& next : sequence->animationTracks)
				{
					if (next.slotId == animation.slotId && next.startMs > animation.startMs)
					{
						endMs = (std::min)(endMs, next.startMs);
					}
				}

				KOUKU_WORLD_ANIMATION_INFO info;
				info.strClipName = animation.clipName;
				info.strSlotId = animation.slotId;
				info.strDisplayName = animation.displayName;
				info.iLocalStartMs = animation.startMs;
				info.fInstanceSpeed = instance.playbackSpeed;
				info.fTrackPlaybackRate = animation.playbackRate;

				if (!animation.loop && animation.sourceEndMs > animation.sourceStartMs)
				{
					const double naturalEnd = animation.startMs + (animation.sourceEndMs - animation.sourceStartMs) /
																	  double(animation.playbackRate);

					endMs = (std::min)(endMs, static_cast<uint32_t>(std::ceil(naturalEnd)));
				}

				info.fStartMs = instance.startDelayMs + animation.startMs / static_cast<double>(instance.playbackSpeed);
				info.fEndMs = instance.startDelayMs + endMs / static_cast<double>(instance.playbackSpeed);
				info.fPlaybackRate = animation.playbackRate * instance.playbackSpeed;
				info.iSourceStartMs = animation.sourceStartMs;
				info.iSourceEndMs = animation.sourceEndMs;
				info.bLoop = animation.loop;
				info.bHoldLastFrame = animation.holdLastFrame;
				row.AnimationTracks.push_back(std::move(info));
			}

			row.iEmissionCount = sequence->objectMotion.EmissionCount();

			const double span =
				instance.startDelayMs + static_cast<double>(sequence->durationMs) / instance.playbackSpeed;

			row.iDurationMs = static_cast<uint32_t>((std::clamp)(span, 1.0, static_cast<double>(UINT32_MAX)));
			float3_t placedPosition;

			if (level && level->Try_GetWorldSequencePlacementBaseline(instance, placedPosition))
			{
				row.bHasBoundPlacement = true;
				row.fBoundX = placedPosition.x;
				row.fBoundZ = placedPosition.z;
			}

			resources.push_back(std::move(row));
		}

		for (const auto& object : document->Get_ObjectResources())
		{
			bool hasDefault = false;

			for (const auto& resource : resources)
			{
				if (resource.strObjectResourceId == object.objectId && resource.bDefaultMotion)
				{
					hasDefault = true;
					break;
				}
			}

			if (hasDefault)
			{
				continue;
			}

			KOUKU_WORLD_SEQUENCE_RESOURCE row;
			row.strObjectResourceId = object.objectId;
			row.strObjectDisplayName = object.displayName;
			row.strDisplayName = object.displayName;
			row.strAnchorKind = object.anchorKind;
			row.bEnabled = false;

			if (!object.motionInstanceIds.empty())
			{
				row.strInstanceId = object.objectId;
				row.bMotionGroup = true;
				row.bDefaultMotion = true;
				row.bEnabled = true;
				row.bSupportsPlacement = object.anchorKind == "WORLD";
				row.iEmissionCount = 0u;

				for (const auto& memberId : object.motionInstanceIds)
				{
					auto member = resources.begin();

					while (member != resources.end() && (member->strInstanceId != memberId || member->bMotionGroup))
					{
						++member;
					}

					const auto* instance = document->Find_Instance(memberId);
					const auto* sequence = instance ? document->Find_Template(instance->templateId) : nullptr;
					const auto* model = instance && instance->bindings.size() == 1u
											? document->Find_ObjectResource(instance->bindings.front().targetId)
											: nullptr;

					// 판단 3. Collider track은 기존 Server geometry 투영과 Client preview가 소비하므로 그룹 자체를 비활성화하지 않는다.
					if (member == resources.end() || !sequence || !model || model->modelAssetId.empty() ||
						!model->motionInstanceIds.empty() || model->combatBody || instance->walkableSurface ||
						instance->anchorKind != "WORLD" ||
						instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
						(instance->motionEnd != WORLD_SEQUENCE_MOTION_END::STOP &&
						 instance->motionEnd != WORLD_SEQUENCE_MOTION_END::LOOP))
					{
						row.bEnabled = false;
						row.bSupportsPlacement = false;
						continue;
					}

					if (!member->bEnabled)
					{
						continue;
					}

					if (row.iEmissionCount == 0u)
					{
						row.SavedPosition = member->SavedPosition;
					}
					else if (row.SavedPosition != member->SavedPosition)
					{
						row.bSupportsPlacement = false;
					}

					row.bSupportsPlacement = row.bSupportsPlacement && member->bSupportsPlacement &&
											 member->strAnchorKind == object.anchorKind;

					const double span = instance->startDelayMs +
										static_cast<double>(sequence->PresentationSpanMs()) / instance->playbackSpeed;

					row.iDurationMs =
						(std::max)(row.iDurationMs,
								   static_cast<uint32_t>(
									   (std::clamp)(std::ceil(span), 1.0, static_cast<double>(UINT32_MAX))));
					row.iEmissionCount += member->iEmissionCount;
					row.AnimationClips.insert(
						row.AnimationClips.end(),
						member->AnimationClips.begin(),
						member->AnimationClips.end());
				}

				row.bEnabled = row.bEnabled && row.iEmissionCount > 0u;
			}

			row.bUntilDestroyed = object.combatBody && object.combatBody->lifetimePolicy == "UNTIL_DESTROYED";
			row.iMaximumHp = object.combatBody ? object.combatBody->maxHp : 0u;
			resources.push_back(std::move(row));
		}

		// 판단 4. 원본 motion은 Logic·편집에서 계속 조회할 수 있게 남긴다. Object Append는
		// 같은 이름의 g0 기본값 대신 유일하게 결정된 완전한 motion group을 선택하도록 연결한다.
		for (auto& donor : resources)
		{
			if (!donor.bDefaultMotion || donor.bMotionGroup)
			{
				continue;
			}

			string ownerId;
			bool ambiguous = false;

			for (const auto& group : resources)
			{
				if (!group.bMotionGroup || !group.bEnabled)
				{
					continue;
				}

				const auto* object = document->Find_ObjectResource(group.strObjectResourceId);

				if (!object || std::find(
								   object->motionInstanceIds.begin(),
								   object->motionInstanceIds.end(),
								   donor.strInstanceId) == object->motionInstanceIds.end())
				{
					continue;
				}

				if (!ownerId.empty())
				{
					ambiguous = true;
					break;
				}

				ownerId = group.strObjectResourceId;
			}

			if (!ambiguous)
			{
				donor.strAppendGroupObjectId = std::move(ownerId);
			}
		}
	}

	const string status =
		document
			? "World animation clips: drag their center or edges directly in the Animation timeline. Save commits the draft."
			: "Enter KoukuSaydon or open Object Tool to load saved Objects.";

	workbench.Set_WorldSequenceResources(std::move(resources), status);
}

// 이 const 포인터는 WorldObjectTool의 draft를 읽도록 빌려 주며 소유권을 넘기지 않는다. 문서가 교체된 뒤에는 이전 포인터를 계속 쓰지 않고 다시 조회해야 한다.
// 직접 호출 · CDevTool_Manager::Update_AnimationAndBundleRequests(SequencerPreviewRequests.cpp)
const CWorldSequenceDocument* CDevTool_Manager::Find_CompositionPreviewWorldSource() const
{
	// 저작 미리보기는 직접 Animation 레인에서 편집하는 WorldObjectTool의 draft를 읽는다.
	// 제품 재생은 기존 경로를 통해 게시된 문서를 읽는다.
	return m_pWorldObjectTool ? m_pWorldObjectTool->Get_AuthoringDraftDocument() : nullptr;
}

// 직접 호출 · CDevTool_Manager::Update_WorldObjectAuthoring(AuthoringPreviewUpdate.cpp)
// 지정한 디버그 도구를 합성 미리보기의 소유자로 등록하는 처리를 공용 미리보기 세션에 맡긴다.
void CDevTool_Manager::Claim_CompositionPreviewOwner(const DEBUG_TOOL owner)
{
	m_AuthoringPreview.Claim(owner, m_ActionWorkbenches);
}

// 직접 호출 · CDevTool_Manager::Reset_ArenaPlayback(AuthoringFrame.cpp)
// 입력 owner를 m_AuthoringPreview.Stop에 전달한다. m_AuthoringPreview에 Stop를 호출해 진행 중인 동작을 정지한다. 입력에는 owner를 사용한다.
void CDevTool_Manager::Stop_CompositionPreview(const DEBUG_TOOL owner)
{
	m_AuthoringPreview.Stop(
		owner,
		{m_ActionWorkbenches, m_SequencePlayback, m_ToolWorkspace, m_Presentation.Find_RaidPlayer()});
}

NS_END
