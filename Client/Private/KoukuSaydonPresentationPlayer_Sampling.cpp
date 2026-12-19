#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "imgui.h"
#include "KoukuPresentationSampling.h"
#include "KoukuSaydonCompositionDocument.h"
#include "Level_KoukuSaydonArena.h"
#include "KoukuPresentationLookup.h"
#include "Loading_EffectCatalog.h"
#include "EffectV2_Runtime.h"
#include "EffectCompositionModelPreview.h"
#include "EffectFailureDiagnostic.h"
#include "GameInstance.h"
#include "Character.h"
#include "Model.h"
#include "Transform.h"
#include "Gameplay/KoukuTargetTracking.h"
#include "ActionPresentationTimeline.h"
#include "Engine_RenderTypes.h"
#include "Profiler.h"
#include <memory_resource>

using namespace LostArk::Shared;

NS_BEGIN(Client::KoukuPresentation)
// 카운터 연출의 잔상이 원본 자세를 따라갈 때 사용할 경과 시간을 초로 구한다.
float Counter_AfterimageAgeSeconds(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const double clockMs)
{
	// 판단 1. clockMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(clockMs))
	{
		return -1.f;
	}

	for (const auto& box : pattern.LogicOccurrences)
	{
		if (!box.bEnabled || !box.iDurationMs || clockMs < box.iStartMs ||
			clockMs >= double(box.iStartMs) + box.iDurationMs)
		{
			continue;
		}

		const auto logic = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& value)
			{
				return value.strLogicId == box.strLogicId;
			});

		if (logic != document.Logics.end() && logic->strLogicType == "DURATION" &&
			logic->strJudgementKind == "COUNTER_WINDOW")
		{
			return float((clockMs - box.iStartMs) * .001);
		}
	}

	return -1.f;
}

// 현재 재생 구간이 돌진 잔상 표시를 활성화하는 구간인지 검사한다. 재생 시각의 단위는 밀리초다.
bool Charge_AfterimageActive(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const float clockMs,
	bool& backstep,
	CSkeletalAfterimage::SETTINGS& settings,
	const float previousClockMs,
	const bool counterCueActive)
{
	backstep = false;

	// 판단 1. clockMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if ((pattern.strActorProfileId != "MN_RPCT_05" && pattern.strActorProfileId != "MN_RPCZ_00") ||
		!std::isfinite(clockMs))
	{
		return false;
	}

	double stageStart = 0.0;

	for (const auto& stage : pattern.Stages)
	{
		for (const auto& animation : stage.AnimationOccurrences)
		{
			// Admit exact enabled native notify identities, not a same-named clip
			// on an unrelated actor/action. Native timings remain per occurrence.
			const auto& sourceStage = animation.strSourceStageId;
			const bool warmup =
				pattern.strActorProfileId == "MN_RPCT_05" && animation.strProfileId == "MN_RPCT_05" &&
				animation.iSourceActionId == 4219863u && animation.strRuntimeClip == "rpct00_att_battle_22_01" &&
				(sourceStage == "stage-000" || sourceStage == "stage-003" || sourceStage == "stage-008");
			const bool dash = pattern.strActorProfileId == "MN_RPCT_05" && animation.strProfileId == "MN_RPCT_05" &&
							  animation.iSourceActionId == 4219863u &&
							  animation.strRuntimeClip == "rpct00_att_battle_22_04" &&
							  (sourceStage == "stage-001" || sourceStage == "stage-009");
			const bool backwardClip = animation.strRuntimeClip == "rpct00_att_battle_34_04";
			const bool forwardClip = animation.strRuntimeClip == "rpct00_att_battle_34_03";
			const bool backstepSource =
				pattern.strActorProfileId == "MN_RPCT_05" && animation.strProfileId == "MN_RPCT_07" &&
				((animation.iSourceActionId == 4219951u &&
				  ((backwardClip && (sourceStage == "stage-004" || sourceStage == "stage-010")) ||
				   (forwardClip && (sourceStage == "stage-005" || sourceStage == "stage-011")))) ||
				 (sourceStage == "stage-000" &&
				  ((backwardClip && animation.iSourceActionId == 4219922u) ||
				   (forwardClip && (animation.iSourceActionId == 4219923u || animation.iSourceActionId == 4219964u)) ||
				   (animation.iSourceActionId == 4219920u && animation.strRuntimeClip == "rpct00_att_battle_34_01") ||
				   (animation.iSourceActionId == 4219921u && animation.strRuntimeClip == "rpct00_att_battle_34_02"))));
			const bool koukuCharge =
				pattern.strActorProfileId == "MN_RPCZ_00" && animation.strProfileId == "MN_RPCZ_00" &&
				animation.iSourceActionId == 4219776u &&
				((sourceStage == "stage-000" && animation.strRuntimeClip == "rpcz00_att_battle_6_01") ||
				 (sourceStage == "stage-001" && animation.strRuntimeClip == "rpcz00_att_battle_6_02") ||
				 (sourceStage == "stage-002" && animation.strRuntimeClip == "rpcz00_att_battle_6_03") ||
				 (sourceStage == "stage-003" && animation.strRuntimeClip == "rpcz00_att_battle_6_04"));

			if (!warmup && !dash && !backstepSource && !koukuCharge)
			{
				continue;
			}

			const bool koukuBlueRim = koukuCharge && sourceStage == "stage-002";
			const double notifyMs = warmup                                      ? 209.0039998292923
									: dash                                      ? 198.05499911308289
									: koukuCharge && sourceStage == "stage-000" ? 269.27900314331055
																				: 0.0;
			const double durationMs = koukuCharge ? (koukuBlueRim ? 1200.0000476837158 : 1149.999976158142) : 50.0;
			const double localMs = clockMs - stageStart - animation.iStartOffsetMs;
			const double sourceMs = animation.iSourceStartMs + localMs * animation.fPlayRate;

			if (localMs < 0.0 || localMs >= animation.iPlayMs || animation.iSourceStartMs >= notifyMs + durationMs ||
				(animation.iSourceEndMs && sourceMs >= animation.iSourceEndMs))
			{
				continue;
			}

			const bool inWindow = sourceMs >= notifyMs && sourceMs < notifyMs + durationMs;
			const double previousSourceMs =
				animation.iSourceStartMs +
				(previousClockMs - stageStart - animation.iStartOffsetMs) * animation.fPlayRate;

			// A short native notify can pass wholly between displayed frames.
			// Deliver one current pose on a continuous clock crossing, never
			// synthesize past poses after seek, rewind, pause or discontinuity.
			const bool crossedWindow = previousClockMs >= 0.f && clockMs > previousClockMs &&
									   clockMs <= previousClockMs + 150.f && previousSourceMs < notifyMs &&
									   sourceMs >= notifyMs;

			if (!inWindow && !crossedWindow)
			{
				continue;
			}

			backstep = backstepSource;
			settings = {};
			settings.sourceChannels = true;
			settings.capturePoseChanges = true;
			settings.sampleIntervalSeconds = koukuCharge ? .2f : warmup ? .1f : .005f;
			settings.sampleLifetimeSeconds = koukuCharge ? .4f : warmup ? .6f : .5f;
			settings.maxSamples = 64u;
			settings.sourceInitialAlpha = koukuCharge ? .6f : warmup ? .8f : 1.f;
			// New Kouku trail uses native .6. While replacing the authored
			// counter cue, keep its requested .70 peak as a separate multiplier.
			settings.userAlphaScale = koukuCharge ? (counterCueActive ? .70f / .6f : 1.f)
									  : backstep  ? .19f
									  : warmup    ? .475f
												  : .38f;
			settings.sourceColorIntensity = koukuCharge || warmup ? .6f : 1.f;
			settings.color = warmup         ? float4_t{65.f / 255.f, 147.f / 255.f, 243.f / 255.f, 1.f}
							 : koukuBlueRim ? float4_t{0.f, 0.f, 1.f, 1.f}
											: float4_t{0.f, 0.f, 0.f, 0.f};
			settings.endColor = warmup ? float4_t{0.f, 0.f, 0.f, 1.f} : float4_t{0.f, 0.f, 0.f, 0.f};
			settings.ambientStart = {0.f, 0.f, 0.f, warmup || koukuCharge ? 0.f : 1.f};
			settings.ambientEnd = {0.f, 0.f, 0.f, warmup ? 1.f : 0.f};
			return true;
		}

		stageStart += stage.iDurationMs;
	}

	return false;
}

// 직접 호출 · CKoukuSaydonPresentationPlayer::Is_RandomTargetActive(KoukuSaydonPresentationPlayer.cpp)
// 지정 효과와 현재 시각에 적용할 무작위 대상 선택 창을 조회한다.
const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* Random_TargetWindow(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const float clockMs,
	const string_view effectId,
	bool* controlled)
{
	if (controlled)
	{
		*controlled = false;
	}

	const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* active = nullptr;

	for (const auto& box : pattern.LogicOccurrences)
	{
		if (!box.bEnabled)
		{
			continue;
		}

		const auto definition = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& logic)
			{
				return logic.strLogicId == box.strLogicId;
			});

		// 판단 1. document.Logics의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (definition == document.Logics.end() || definition->strJudgementKind != "BOSS_RANDOM_TARGET" ||
			(!effectId.empty() && definition->Tracking.strTrackingPresentationOccurrenceId != effectId))
		{
			continue;
		}

		if (controlled)
		{
			*controlled = true;
		}

		if (clockMs >= box.iStartMs && clockMs < double(box.iStartMs) + box.iDurationMs)
		{
			active = &box;
		}
	}

	return active;
}

// 대상과 배우 사이의 수평 방향이 유효하면 원본 모델 기준축을 보존한 피벗을 만든다. 방향을 구할 수 없으면 실패한다.
bool Random_TargetPivot(
	const float4x4_t& owner, const float3_t& target, const float forwardYawOffset, float4x4_t& output)
{
	const float dx = target.x - owner._41, dz = target.z - owner._43;

	// 판단 1. dx가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(dx) || !std::isfinite(dz) || dx * dx + dz * dz <= .000001f)
	{
		return false;
	}

	const auto matrix = XMLoadFloat4x4(&owner);

	// Preserve the body profile basis used by source bone attachments.
	XMStoreFloat4x4(
		&output,
		XMMatrixScaling(
			XMVectorGetX(XMVector3Length(matrix.r[0])),
			XMVectorGetX(XMVector3Length(matrix.r[1])),
			XMVectorGetX(XMVector3Length(matrix.r[2]))) *
			XMMatrixRotationY(std::atan2(dx, dz) - XMConvertToRadians(forwardYawOffset)) *
			XMMatrixTranslation(owner._41, owner._42, owner._43));

	return true;
}

bool Validate_EffectAnchor(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const OCCURRENCE& box,
	string& status,
	const bool collider)
{
	const auto reject = [&](const char* reason)
	{
		status = string(reason) + ": " + box.strOccurrenceId;
		return false;
	};

	// 판단 1. 원본 시각 키가 들어 있는 이펙트는 실제 자원 길이로 시간 범위를 검증한다. 대응 자원이 없으면 임의 길이로
	// 장면의 재생 시계를 승인하지 않는다.
	if (!box.Effect.EffectSourceTimeKeys.empty())
	{
		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&](const auto& value)
			{
				return value.strResourceId == box.strResourceId;
			});

		if (resource == document.PresentationResources.end() ||
			!box.Has_ValidEffectSourceTimeKeys(resource->iDurationMs))
		{
			return reject("Original scene Effect clock requires its fixed MAP owner and retained source window");
		}
	}

	const auto stableId = [](const string& value)
	{
		return !value.empty() && value.size() <= 128u && value != "." && value != ".." &&
			   std::all_of(
				   value.begin(),
				   value.end(),
				   [](const unsigned char c)
				   {
					   return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
							  c == '-' || c == '.';
				   });
	};
	const bool worldBoneCollider = collider && box.Anchor.strAnchorKind == "WORLD" && box.Anchor.bFollowBoss &&
								   box.Anchor.strBoneTarget == "BODY" && !box.Anchor.strBone.empty();

	if (!box.Anchor.strWorldEffectTrackId.empty() &&
		(!worldBoneCollider || box.Anchor.strBoneRotation != "BONE" || box.Anchor.strWorldOccurrenceId.empty() ||
		 !stableId(box.Anchor.strWorldEffectTrackId)))
	{
		return reject(
			"World Effect track requires a following WORLD BODY bone Collider and its exact World occurrence");
	}

	if ((box.Anchor.strAnchorKind != "BOSS" && box.Anchor.strAnchorKind != "WORLD" &&
		 box.Anchor.strAnchorKind != "MAP") ||
		(box.Anchor.strBoneTarget != "BODY" && box.Anchor.strBoneTarget != "WEAPON") ||
		(!box.Anchor.strBone.empty() && !stableId(box.Anchor.strBone)) || box.Anchor.iWorldEmissionIndex > 127u)
	{
		return reject("Invalid Effect anchor, bone or World emission index");
	}

	if (box.Anchor.strBoneRotation != "TARGET_YAW" &&
		(box.Anchor.strBoneRotation != "BONE" ||
		 (!worldBoneCollider &&
		  (box.Anchor.strAnchorKind != "BOSS" || box.Anchor.strBone.empty() || (collider && !box.Anchor.bFollowBoss)))))
	{
		return reject("Bone rotation requires an explicit boss bone, or a following WORLD BODY Collider bone");
	}

	if (collider && box.Anchor.strAnchorKind == "WORLD" && !box.Anchor.strBone.empty() && !worldBoneCollider)
	{
		return reject("WORLD Collider bone requires a following BODY anchor");
	}

	if (box.Anchor.strAnchorKind == "MAP" &&
		(box.Anchor.bFollowBoss || !box.Anchor.strBone.empty() || box.Anchor.strBoneTarget != "BODY" ||
		 !box.Anchor.strWorldId.empty() || !box.Anchor.strWorldOccurrenceId.empty() ||
		 (collider && box.Anchor.iWorldEmissionIndex != 0u)))
	{
		return reject("MAP presentation requires a fixed position without a bone or World dependency");
	}

	if (box.Anchor.strAnchorKind == "WORLD")
	{
		if (box.Anchor.strWorldId.empty() || std::none_of(
												 document.Worlds.begin(),
												 document.Worlds.end(),
												 [&](const auto& world)
												 {
													 return world.strWorldId == box.Anchor.strWorldId;
												 }))
		{
			return reject("Effect needs an existing World anchor");
		}
	}
	else if (!box.Anchor.strWorldId.empty())
	{
		return reject("Only a WORLD Effect can name a World anchor");
	}

	if (box.Anchor.strBoneTarget == "WEAPON" && (box.Anchor.strAnchorKind != "BOSS" || box.Anchor.strBone.empty()))
	{
		return reject("WEAPON Effect requires a boss anchor and an explicit weapon bone");
	}

	if (!box.Anchor.strWorldOccurrenceId.empty())
	{
		const auto owner = std::find_if(
			pattern.WorldOccurrences.begin(),
			pattern.WorldOccurrences.end(),
			[&](const auto& world)
			{
				return world.strOccurrenceId == box.Anchor.strWorldOccurrenceId;
			});
		const auto world = owner == pattern.WorldOccurrences.end()
							   ? document.Worlds.end()
							   : std::find_if(
									 document.Worlds.begin(),
									 document.Worlds.end(),
									 [&](const auto& value)
									 {
										 return value.strWorldId == owner->strWorldId;
									 });

		if (!stableId(box.Anchor.strWorldOccurrenceId) || world == document.Worlds.end())
		{
			return reject("Effect needs an existing World occurrence in the same Pattern");
		}

		if (box.Anchor.strAnchorKind == "WORLD")
		{
			if (box.Anchor.strWorldId != owner->strWorldId)
			{
				return reject("Effect World occurrence must match its World anchor");
			}
		}
		// 예외 1. 월드 동반 이펙트는 해당 패턴의 실제 월드 발생에서 지정한 동반 자원과 동일해야 한다.
		// 예외 2. 연출 발생의 WORLD 앵커·월드 발생 ID·이펙트 종류가 한 쌍으로 대응하지 않으면 다른 패턴의 월드 객체에
		// 붙을 수 있어 거절한다.
		else if (
			world->strCompanionEffectResourceId != box.strResourceId ||
			std::any_of(
				pattern.PresentationOccurrences.begin(),
				pattern.PresentationOccurrences.end(),
				[&](const auto& other)
				{
					if (other.strOccurrenceId == box.strOccurrenceId || other.Anchor.strAnchorKind == "WORLD" ||
						other.Anchor.strWorldOccurrenceId != box.Anchor.strWorldOccurrenceId)
					{
						return false;
					}

					return std::any_of(
						document.PresentationResources.begin(),
						document.PresentationResources.end(),
						[&](const auto& resource)
						{
							return resource.strResourceId == other.strResourceId && resource.eKind == KIND::EFFECT;
						});
				}))
		{
			return reject("Effect companion needs one matching World box/resource in the same Pattern");
		}
	}

	return true;
}

// 타임라인 occurrence의 위치 설정을 월드 배치 입력으로 해석한다.
optional<CWorldSequencePlayer::OBJECT_PLACEMENT> WorldPlacementFromOccurrence(
	const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& box)
{
	if (!box.Placement)
	{
		return {};
	}

	const auto& value = *box.Placement;

	return CWorldSequencePlayer::OBJECT_PLACEMENT{
		{float(value.Position[0]), float(value.Position[1]), float(value.Position[2])},
		{float(value.RotationDegrees[0]), float(value.RotationDegrees[1]), float(value.RotationDegrees[2])},
		{float(value.Scale[0]), float(value.Scale[1]), float(value.Scale[2])}};
}

// 카메라 연출 종료 후 원래 상태로 돌아가는 시간 간격을 밀리초로 구한다.
uint32_t Camera_ReturnMs(const RESOURCE& resource, const bool authoring)
{
	if (resource.eKind != KIND::CAMERA)
	{
		return 0u;
	}

	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. level의 멤버 Ensure_CameraShotAuthoring에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!level)
	{
		return 0u;
	}

	if (authoring)
	{
		string status;

		if (!level->Ensure_CameraShotAuthoring(status))
		{
			return 0u;
		}
	}

	const auto& shots = authoring ? level->Get_CameraShots() : level->Get_PublishedCameraShots();
	const auto found = std::find_if(
		shots.begin(),
		shots.end(),
		[&](const auto& shot)
		{
			return shot.strShotId == resource.strAssetId;
		});

	return found == shots.end() ? 0u : found->iBlendOutMs;
}

bool Make_Pivot(
	const OCCURRENCE& box,
	const float4x4_t& root,
	const shared_ptr<Engine::CModel>& model,
	float4x4_t& result,
	const ANIMATION_MODEL_TARGET_VIEW* weaponView,
	float4x4_t* sampledBasis,
	const bool planarBone)
{
	float4x4_t anchor = root;

	if (!box.Anchor.strBone.empty())
	{
		EFFECT_V2_TARGET_VIEW view;

		if (box.Anchor.strBoneTarget == "WEAPON")
		{
			// 판단 1. weaponView의 멤버 Model에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!weaponView)
			{
				return false;
			}

			view.pModel = weaponView->Model;
			view.BoneRoot = weaponView->BoneRoot;
			view.YawBasis = weaponView->TargetRoot;
		}
		else if (box.Anchor.strBoneTarget == "BODY")
		{
			view.pModel = model;
			view.BoneRoot = root;
			view.YawBasis = root;
		}
		else
		{
			return false;
		}

		if (!view.pModel || !view.pModel->Has_Bone(box.Anchor.strBone.c_str()))
		{
			return false;
		}

		// 판단 2. XMLoadFloat4x4도 anchor를 사용하므로 먼저 Resolve_TargetPivot의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CEffectV2Object::Resolve_TargetPivot(
				view,
				box.Anchor.strBone,
				box.Anchor.strBoneRotation == "BONE" ? CEffectV2Object::PIVOT_ROTATION::BONE
													 : CEffectV2Object::PIVOT_ROTATION::TARGET_YAW,
				anchor))
		{
			return false;
		}
	}

	matrix_t basis = XMLoadFloat4x4(&anchor);

	for (size_t axis = 0; axis < 3u; ++axis)
	{
		// 판단 3. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
		if (XMVectorGetX(XMVector3LengthSq(basis.r[axis])) < 0.000001f)
		{
			return false;
		}

		basis.r[axis] = XMVector3Normalize(basis.r[axis]);
	}

	if (sampledBasis)
	{
		XMStoreFloat4x4(sampledBasis, basis);
	}

	matrix_t placed =
		XMMatrixScaling(float(box.Transform.Scale[0]), float(box.Transform.Scale[1]), float(box.Transform.Scale[2])) *
		XMMatrixRotationRollPitchYaw(
			XMConvertToRadians(float(box.Transform.RotationDegrees[0])),
			XMConvertToRadians(float(box.Transform.RotationDegrees[1])),
			XMConvertToRadians(float(box.Transform.RotationDegrees[2]))) *
		XMMatrixTranslation(
			float(box.Transform.PositionOffset[0]),
			float(box.Transform.PositionOffset[1]),
			float(box.Transform.PositionOffset[2])) *
		basis;

	if (planarBone && box.Anchor.strBoneRotation == "BONE")
	{
		// Compose the authored box in the full bone/socket basis before projecting
		// its final heading onto Server combat's XZ plane. A mouth's local fire
		// axis need not be the bone's +Z axis.
		const float x = XMVectorGetX(placed.r[2]), z = XMVectorGetZ(placed.r[2]);
		const float horizontal = x * x + z * z;

		// 판단 4. horizontal가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(horizontal) || horizontal < 0.00000001f)
		{
			return false;
		}

		const vector_t position = placed.r[3];
		placed = XMMatrixScaling(
					 float(box.Transform.Scale[0]),
					 float(box.Transform.Scale[1]),
					 float(box.Transform.Scale[2])) *
				 XMMatrixRotationY(std::atan2(x, z));
		placed.r[3] = position;
	}

	XMStoreFloat4x4(&result, placed);

	return true;
}

// 선택한 부착·배치 입력을 바탕으로 이펙트 실행에 전달할 피벗을 구성한다.
bool Make_ResolvedEffectPivot(const OCCURRENCE& box, const float4x4_t& anchor, float4x4_t& output)
{
	auto placed = box;
	placed.Anchor.strBone.clear();

	const matrix_t basis = XMLoadFloat4x4(&anchor);

	for (size_t axis = 0u; axis < 3u; ++axis)
	{
		const float scale = XMVectorGetX(XMVector3Length(basis.r[axis]));
		placed.Transform.PositionOffset[axis] *= scale;
		placed.Transform.Scale[axis] *= scale;
	}

	return Make_Pivot(placed, anchor, {}, output);
}

// 이펙트가 재생 도중 시간별 피벗을 요청할 수 있도록 샘플 함수를 만든다.
CEffectV2Object::PIVOT_SAMPLER Effect_PivotSampler(
	const OCCURRENCE& box,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& rootHistory,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& anchorHistory,
	CEffectV2Object::PIVOT_SAMPLER exactRoot)
{
	if (box.Anchor.strAnchorKind == "MAP" || !box.Anchor.bFollowBoss)
	{
		return {};
	}

	if (exactRoot && box.Anchor.strAnchorKind == "BOSS" && box.Anchor.strBone.empty())
	{
		return [box, exactRoot = std::move(exactRoot)](float seconds, float4x4_t& output, string& error)
		{
			float4x4_t root;

			return exactRoot(box.iStartMs / 1000.f + seconds, root, error) && Make_Pivot(box, root, {}, output);
		};
	}

	const bool resolved = box.Anchor.strAnchorKind == "WORLD" || !box.Anchor.strBone.empty();

	return [box,
			history = resolved ? anchorHistory : rootHistory,
			resolved](float seconds, float4x4_t& output, string& error)
	{
		// 판단 1. history의 멤버 Sample에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!history)
		{
			error = "Effect anchor history is unavailable.";
			return false;
		}

		float4x4_t recorded;

		if (!history->Sample(box.iStartMs / 1000.f + seconds, recorded, error))
		{
			return false;
		}

		if (resolved ? Make_ResolvedEffectPivot(box, recorded, output) : Make_Pivot(box, recorded, {}, output))
		{
			return true;
		}

		error = "Recorded Effect anchor cannot form its authored pivot.";
		return false;
	};
}

// V2 이펙트 런타임에서 사용할 시간별 피벗 샘플 함수를 구성한다.
CEffectV2Object::PIVOT_SAMPLER Effect_V2PivotSampler(
	const OCCURRENCE& box,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& rootHistory,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& anchorHistory,
	CEffectV2Object::PIVOT_SAMPLER exactRoot)
{
	auto sampler = Effect_PivotSampler(box, rootHistory, anchorHistory, std::move(exactRoot));

	if (!sampler || !box.Effect.iEffectSourceStartMs)
	{
		return sampler;
	}

	return
		[sampler = std::move(sampler),
		 sourceStart = box.Effect.iEffectSourceStartMs / 1000.f](float sourceSeconds, float4x4_t& output, string& error)
	{
		return sampler((std::max)(0.f, sourceSeconds - sourceStart), output, error);
	};
}

// 대표 호출 위치 · KoukuPresentation::Make_SourceAnchorSampler (elementId에 resource.strElementId 전달)
// 표시 중인 문서 요소의 활성 부착 설정을 수집한다. elementId가 주어지면 그 요소의 따라가기 앵커만 확인한다.
SOURCE_ATTACHMENTS Source_Attachments(const EFFECT_DOCUMENT_DESC& document, const string& elementId)
{
	SOURCE_ATTACHMENTS result;

	// 판단 1. result에 넣을 값은 document.Elements의 각 항목에서 가져온다.
	for (const auto& element : document.Elements)
	{
		const auto& attachment = element.ActionCueAttachment;

		if (element.bVisible && (elementId.empty() || element.strElementId == elementId) && attachment.bEnabled &&
			attachment.bFollow && attachment.strModelCueId.empty())
		{
			result.push_back(attachment);
		}
	}

	return result;
}

// 원본 자세에서 가져온 행렬 성분이 앵커 변환으로 사용할 수 있는지 검사한다.
bool Valid_SourceMatrix(const matrix_t& value)
{
	const float determinant = XMVectorGetX(XMMatrixDeterminant(value));

	return !XMMatrixIsNaN(value) && !XMMatrixIsInfinite(value) && std::isfinite(determinant) &&
		   std::abs(determinant) > 1.e-12f;
}

bool Build_SourceAnchorWorlds(
	const SOURCE_ATTACHMENTS& attachments,
	const EFFECT_V2_TARGET_VIEW& view,
	const float4x4_t& root,
	const SOURCE_BONES& bones,
	SOURCE_BONES& anchors,
	string& error)
{
	SOURCE_BONES staged;
	float4x4_t ownerPivot;
	const bool needsBones = std::any_of(
		attachments.begin(),
		attachments.end(),
		[](const auto& value)
		{
			return value.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW;
		});

	matrix_t delta = XMMatrixIdentity();

	if (needsBones)
	{
		// 판단 1. XMLoadFloat4x4도 ownerPivot를 사용하므로 먼저 Resolve_TargetPivot의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CEffectV2Object::Resolve_TargetPivot(view, "", CEffectV2Object::PIVOT_ROTATION::TARGET_YAW, ownerPivot) ||
			!Valid_SourceMatrix(XMLoadFloat4x4(&ownerPivot)) || !Valid_SourceMatrix(XMLoadFloat4x4(&root)))
		{
			error = "Kouku source attachment owner root is unavailable or singular.";
			return false;
		}

		delta = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ownerPivot)) * XMLoadFloat4x4(&root);
	}

	for (const auto& attachment : attachments)
	{
		// 판단 2. 빈 슬롯 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (attachment.strRuntimeAnchorSlotId.empty())
		{
			error = "Kouku source attachment has no runtime slot.";
			return false;
		}

		matrix_t anchor;

		if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			const auto* camera = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

			if (!camera)
			{
				error = "Kouku source camera anchor is unavailable.";
				return false;
			}

			anchor = XMLoadFloat4x4(camera);
		}
		else
		{
			const auto bone = bones.find(attachment.strRuntimeBoneName);

			// 판단 3. bones의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (bone == bones.end())
			{
				error = "Kouku source bone is unavailable: " + attachment.strRuntimeBoneName;
				return false;
			}

			matrix_t raw = XMLoadFloat4x4(&bone->second);

			// Both Kouku/Saydon cooked rigs already carry a 100x root basis.
			// CModel applies the actor pre-scale (G1 0.017 -> 1.7, G2 Kouku
			// 0.012053 -> 1.2053). Metre-based offsets consume that basis
			// directly; preserve animated scale/translation without another x100.
			if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::BONE)
			{
				anchor = raw * XMLoadFloat4x4(&view.BoneRoot);
			}
			// 판단 4. EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW 상태에 들어온 경우의 동작은 XMStoreFloat4x4 호출로 처리한다.
			else if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW)
			{
				float4x4_t normalizedBone, yawAnchor;

				XMStoreFloat4x4(&normalizedBone, raw);

				// 판단 4-1. XMLoadFloat4x4도 yawAnchor를 사용하므로 먼저 Build_OwnerYawBoneAnchorWorld의 결과를 확인한다. 이 경우에는
				// false를 반환한다.
				if (!CEffectPlayback::Build_OwnerYawBoneAnchorWorld(
						normalizedBone,
						view.BoneRoot,
						view.YawBasis,
						yawAnchor))
				{
					error = "Kouku source owner-yaw anchor is invalid.";
					return false;
				}

				anchor = XMLoadFloat4x4(&yawAnchor);
			}
			else
			{
				error = "Unsupported Kouku source attachment orientation.";
				return false;
			}
		}

		const auto& local = attachment.SocketLocalTransform;
		matrix_t world = XMMatrixScaling(local.vScale.x, local.vScale.y, local.vScale.z) *
						 XMMatrixRotationRollPitchYaw(
							 XMConvertToRadians(local.vRotationDegrees.x),
							 XMConvertToRadians(local.vRotationDegrees.y),
							 XMConvertToRadians(local.vRotationDegrees.z)) *
						 XMMatrixTranslation(local.vPosition.x, local.vPosition.y, local.vPosition.z) * anchor;

		if (attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			world *= delta;
		}

		if (!Valid_SourceMatrix(world))
		{
			error = "Kouku source attachment matrix is invalid: " + attachment.strRuntimeAnchorSlotId;
			return false;
		}

		float4x4_t value;

		XMStoreFloat4x4(&value, world);

		const auto [found, inserted] = staged.emplace(attachment.strRuntimeAnchorSlotId, value);

		if (!inserted)
		{
			for (size_t r = 0u; r < 4u; ++r)
			{
				for (size_t c = 0u; c < 4u; ++c)
				{
					if (std::abs(found->second.m[r][c] - value.m[r][c]) > 0.0001f)
					{
						error = "Conflicting Kouku source attachment slot: " + attachment.strRuntimeAnchorSlotId;
						return false;
					}
				}
			}
		}
	}

	anchors = std::move(staged);
	error.clear();

	return true;
}

// 살아 있는 원본 모델의 애니메이션과 본을 확인해 지정 시각의 자세를 샘플링한다.
bool Sample_SourceBones(
	const shared_ptr<CModel>& model,
	const vector<ANCHOR_ANIMATION>& animations,
	span<const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> blendWindows,
	float sampleMs,
	const vector<string>& names,
	SOURCE_BONES& bones,
	string& error)
{
	if (names.empty())
	{
		return true;
	}

	// 판단 1. model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!model)
	{
		error = "Kouku source animation model was released.";
		return false;
	}

	const ANCHOR_ANIMATION* animation = nullptr;
	const ANCHOR_ANIMATION* previous = nullptr;

	for (const auto& value : animations)
	{
		if (sampleMs >= (value.iPoseStartMs == UINT32_MAX ? value.iStartOffsetMs : value.iPoseStartMs))
		{
			previous = animation;
			animation = &value;
		}
	}

	// A leading Effect samples the scheduled clip's first pose before playback starts.
	if (!animation && !animations.empty())
	{
		animation = &animations.front();
	}

	if (!animation)
	{
		error = "Kouku source attachment has no animation at its requested time.";
		return false;
	}

	const auto clipIndex = [&](const string& name)
	{
		uint32_t found = UINT32_MAX;

		for (uint32_t index = 0u; index < model->Get_NumAnimations(); ++index)
		{
			if (const auto* value = model->Get_AnimationName(index); value && name == value)
			{
				if (found != UINT32_MAX)
				{
					return UINT32_MAX;
				}

				found = index;
			}
		}

		return found;
	};
	const uint32_t index = clipIndex(animation->strRuntimeClip);
	float cursor = 0.f, duration = 0.f;

	if (index == UINT32_MAX || !model->Get_AnimationProgress(index, cursor, duration))
	{
		error = "Kouku source animation clip is unavailable: " + animation->strRuntimeClip;
		return false;
	}

	const float age = (std::max)(0.f, sampleMs - animation->iStartOffsetMs);
	const bool loop = animation->strEndPolicy == "LOOP_TO_WINDOW";
	const float elapsed = (std::min)(age, float(animation->iPlayMs));
	const float tps = model->Get_AnimationTickPerSecond(index);
	double sourceMs = 0.0;

	// 판단 2. float도 sourceMs를 사용하므로 먼저 Try_SampleAnimationSourceMs의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
			animation->iSourceStartMs,
			animation->iSourceEndMs,
			elapsed,
			animation->fPlayRate,
			duration * 1000.0 / tps,
			loop,
			sourceMs))
	{
		error = "Kouku source animation range is outside the native clip.";
		return false;
	}

	const float ticks = float(sourceMs * tps / 1000.0);
	vector<uint32_t> indices;

	// 판단 3. indices에 넣을 값은 names의 각 항목에서 가져온다.
	for (const auto& name : names)
	{
		const auto bone = model->Find_BoneIndex(name.c_str());

		if (bone < 0)
		{
			error = "Kouku source bone is unavailable: " + name;
			return false;
		}

		indices.push_back(static_cast<uint32_t>(bone));
	}

	vector<float4x4_t> sampled(indices.size());
	bool sampledPose = false;
	CModel::ANIMATION_TRANSITION_POSE logicPose;
	bool logicActive = false;

	if (!CKoukuSaydonAnimationBlend::Sample_Pose(*model, blendWindows, sampleMs, logicPose, logicActive, error))
	{
		return false;
	}

	if (logicActive)
	{
		sampledPose = model->Sample_AnimationTransitionBoneCombinedMatrices(logicPose, indices, sampled);
	}
	else if (previous && animation->iBlendInMs && age < animation->iBlendInMs)
	{
		CModel::ANIMATION_TRANSITION_POSE pose;
		pose.sourceIndex = clipIndex(previous->strRuntimeClip);
		pose.targetIndex = index;
		pose.targetTicks = ticks;
		pose.durationSeconds = animation->iBlendInMs * .001f;
		pose.elapsedSeconds = age * .001f;
		pose.playRate = animation->fPlayRate;
		float previousDuration = 0.f;

		if (pose.sourceIndex == UINT32_MAX || !model->Get_AnimationProgress(pose.sourceIndex, cursor, previousDuration))
		{
			error = "Kouku source animation blend clip is unavailable.";
			return false;
		}

		const float previousTps = model->Get_AnimationTickPerSecond(pose.sourceIndex);
		double previousMs = 0.0;

		if (!CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
				previous->iSourceStartMs,
				previous->iSourceEndMs,
				previous->iPlayMs,
				previous->fPlayRate,
				previousDuration * 1000.0 / previousTps,
				previous->strEndPolicy == "LOOP_TO_WINDOW",
				previousMs))
		{
			error = "Kouku source animation blend range is outside the native clip.";
			return false;
		}

		pose.sourceTicks = float(previousMs * previousTps / 1000.0);
		sampledPose = model->Sample_AnimationTransitionBoneCombinedMatrices(pose, indices, sampled);
	}
	else
	{
		sampledPose =
			model->Sample_AnimationBoneCombinedMatrices(animation->strRuntimeClip.c_str(), ticks, indices, sampled);
	}

	if (!sampledPose)
	{
		error = "Kouku source animation pose sample failed.";
		return false;
	}

	for (size_t i = 0u; i < names.size(); ++i)
	{
		bones.emplace(names[i], sampled[i]);
	}

	return true;
}

// 원본 모델·본이 유효한 동안 부착 앵커를 샘플링할 콜백을 구성한다.
CKoukuSaydonPresentationPlayer::V1_SOURCE_ANCHOR_SAMPLER Make_SourceAnchorSampler(
	const RESOURCE& resource,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const shared_ptr<CModel>& model,
	const float4x4_t& ownerRoot,
	uint32_t startMs,
	CEffectV2Object::PIVOT_SAMPLER exactRoot,
	float sourceSecondsPerBoxSecond,
	float sourceCycleStartSeconds,
	float sourceStartSeconds)
{
	const auto document = CEffectCatalog::Find_Loaded(resource.strAssetId);

	// 판단 1. document의 멤버 ModelCues에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!document)
	{
		return [](float, const float4x4_t&, SOURCE_BONES&, string& error)
		{
			error = "Prepared Kouku source Effect document is unavailable.";
			return false;
		};
	}

	auto attachments = Source_Attachments(*document, resource.strElementId);

	if (attachments.empty())
	{
		return {};
	}

	// This local FEAR overlay simulates wholly in camera-local coordinates.
	// Its living particles need the current view, never historical world camera motion.
	// Keep the general Product camera-history rejection for every other resource.
	const bool localFearCamera =
		resource.strAssetId == "effect.kouku.fear.screen.full.restore" && document->ModelCues.empty() &&
		!document->SourceModelPreview &&
		std::all_of(
			document->Elements.begin(),
			document->Elements.end(),
			[](const auto& element)
			{
				const auto& attachment = element.ActionCueAttachment;

				return !element.bVisible ||
					   (element.SourceRecipe.bEnabled && element.Detail.Particle.bLocalSpace &&
						!element.SourceTransformTrack && attachment.bEnabled && attachment.bFollow &&
						attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW &&
						attachment.strRuntimeBoneName.empty() && attachment.strModelCueId.empty());
			});
	vector<ANCHOR_ANIMATION> animations;
	uint32_t stageStart = 0u;

	// 판단 2. animations에 넣을 값은 pattern.Stages의 각 항목에서 가져온다.
	for (const auto& stage : pattern.Stages)
	{
		// 판단 2-1. animations에 넣을 값은 stage.AnimationOccurrences의 각 항목에서 가져온다.
		for (auto animation : stage.AnimationOccurrences)
		{
			if (animation.iPoseStartMs == UINT32_MAX)
			{
				animation.iPoseStartMs =
					stageStart + (animation.strOccurrenceId == std::min_element(
																   stage.AnimationOccurrences.begin(),
																   stage.AnimationOccurrences.end(),
																   [](const auto& a, const auto& b)
																   {
																	   return a.iStartOffsetMs != b.iStartOffsetMs
																				  ? a.iStartOffsetMs < b.iStartOffsetMs
																				  : a.strOccurrenceId <
																						b.strOccurrenceId;
																   })
																   ->strOccurrenceId
									  ? 0u
									  : animation.iStartOffsetMs);
			}

			animation.iStartOffsetMs += stageStart;
			animations.push_back(std::move(animation));
		}

		stageStart += stage.iDurationMs;
	}

	std::stable_sort(
		animations.begin(),
		animations.end(),
		[](const auto& a, const auto& b)
		{
			return a.iStartOffsetMs != b.iStartOffsetMs ? a.iStartOffsetMs < b.iStartOffsetMs
														: a.strOccurrenceId < b.strOccurrenceId;
		});
	vector<string> names;

	for (const auto& attachment : attachments)
	{
		if (attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW &&
			std::find(names.begin(), names.end(), attachment.strRuntimeBoneName) == names.end())
		{
			names.push_back(attachment.strRuntimeBoneName);
		}
	}

	// Independent Server combat visuals have no Pattern animation lane. Their
	// explicitly authored source model owns the Effect-local attachment clock.
	// A real Pattern lane remains authoritative when present.
	const auto sourceDocument = animations.empty() && document->SourceModelPreview ? document : nullptr;

	// A resource with no saved model animation previews the selected pose.
	// Product/Pattern timelines still require their authored animation history.
	SOURCE_BONES frozenBones;
	string frozenError;
	const bool freezeResourcePose = animations.empty() && (pattern.strPatternId == "preview.kouku.resource" ||
														   pattern.strPatternId == "preview.kouku.resource.actor");

	if (freezeResourcePose)
	{
		for (const auto& name : names)
		{
			// 판단 3. model의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!model || !model->Has_Bone(name.c_str()))
			{
				frozenError = "Selected Resource Preview model has no source bone: " + name;
				break;
			}

			float4x4_t value;

			XMStoreFloat4x4(&value, model->Get_BoneMatrix(name.c_str()));
			frozenBones.emplace(name, value);
		}
	}

	return [attachments = std::move(attachments),
			animations = std::move(animations),
			names = std::move(names),
			frozenBones = std::move(frozenBones),
			frozenError = std::move(frozenError),
			freezeResourcePose,
			blendWindows = pattern.AnimationBlendWindows,
			weakModel = weak_ptr<CModel>(model),
			ownerRoot,
			startMs,
			sourceDocument,
			sourceSecondsPerBoxSecond,
			sourceCycleStartSeconds,
			sourceStartSeconds,
			localFearCamera,
			exactRoot =
				std::move(exactRoot)](float sourceSeconds, const float4x4_t& root, SOURCE_BONES& anchors, string& error)
	{
		// 판단 4. sourceSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(sourceSeconds) || sourceSeconds < 0.f)
		{
			error = "Invalid Kouku source anchor sample time.";
			return false;
		}

		const float seconds =
			sourceCycleStartSeconds + (std::max)(0.f, (sourceSeconds - sourceStartSeconds) / sourceSecondsPerBoxSecond);

		if (localFearCamera)
		{
			EFFECT_V2_TARGET_VIEW cameraOnlyView;

			return Build_SourceAnchorWorlds(attachments, cameraOnlyView, root, {}, anchors, error);
		}

		// 판단 5. attachments의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (std::any_of(
				attachments.begin(),
				attachments.end(),
				[](const auto& value)
				{
					return value.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW;
				}))
		{
			error = "Kouku Product camera-view source attachment requires recorded camera history.";
			return false;
		}

		EFFECT_V2_TARGET_VIEW view;
		view.pModel = weakModel.lock();
		view.BoneRoot = ownerRoot;
		view.YawBasis = ownerRoot;

		if (exactRoot)
		{
			if (!exactRoot(startMs / 1000.f + seconds, view.BoneRoot, error))
			{
				return false;
			}

			view.YawBasis = view.BoneRoot;
		}

		if (sourceDocument)
		{
			return CKoukuSaydonPresentationPlayer::Sample_SourceAnchorWorlds(
				*sourceDocument,
				view,
				root,
				sourceSeconds,
				anchors,
				error);
		}

		if (freezeResourcePose)
		{
			if (!frozenError.empty())
			{
				error = frozenError;
				return false;
			}

			return Build_SourceAnchorWorlds(attachments, view, root, frozenBones, anchors, error);
		}

		SOURCE_BONES bones;

		return Sample_SourceBones(
				   view.pModel,
				   animations,
				   blendWindows,
				   startMs + seconds * 1000.f,
				   names,
				   bones,
				   error) &&
			   Build_SourceAnchorWorlds(attachments, view, root, bones, anchors, error);
	};
}

// 이펙트의 경과 시간을 원본 애니메이션 시간으로 환산할 재생 배율을 구한다.
float Effect_SourceClockRate(const RESOURCE& resource, const OCCURRENCE& box)
{
	return box.Effect.bFitEffectToDuration
			   ? float(resource.iDurationMs - box.Effect.iEffectSourceStartMs) / float(box.iDurationMs)
			   : 1.f;
}

// 유한한 반복 길이로 경과 초를 나누어 현재 사이클이 시작된 시각을 계산한다.
float Effect_SourceCycleStartSeconds(const float ageSeconds, const float finiteCycleSeconds)
{
	return finiteCycleSeconds > 0.f
			   ? static_cast<float>(
					 std::floor(static_cast<double>(ageSeconds) / finiteCycleSeconds) * finiteCycleSeconds)
			   : 0.f;
}

EFFECT_FIXED_STEP_TRANSFORM_PROVIDER Effect_V1TransformProvider(
	const OCCURRENCE& box,
	const float4x4_t& frozenPivot,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& rootHistory,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& anchorHistory,
	CKoukuSaydonPresentationPlayer::V1_SOURCE_ANCHOR_SAMPLER sourceAnchors,
	float sourceSecondsPerBoxSecond,
	CEffectV2Object::PIVOT_SAMPLER exactRoot,
	float sourceCycleStartSeconds)
{
	// 판단 1. 기존 이펙트 런타임이 사용할 시간별 월드 변환 공급자를 만든다.
	return [sampler = Effect_PivotSampler(box, rootHistory, anchorHistory, std::move(exactRoot)),
			frozenPivot,
			sourceAnchors = std::move(sourceAnchors),
			sourceSecondsPerBoxSecond,
			sourceCycleStartSeconds,
			sourceStart = box.Effect.iEffectSourceStartMs /
						  1000.f](float sourceSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& output, string& error)
	{
		// Trim pre-roll retains the occurrence's birth frame. Later particle
		// births and finite-loop cycles use the continuing Pattern history.
		const float seconds =
			sourceCycleStartSeconds + (std::max)(0.f, (sourceSeconds - sourceStart) / sourceSecondsPerBoxSecond);

		output.RootWorld = frozenPivot;
		output.SourceAnchorWorlds.clear();

		if (sampler && !sampler(seconds, output.RootWorld, error))
		{
			return false;
		}

		if (sourceAnchors && !sourceAnchors(sourceSeconds, output.RootWorld, output.SourceAnchorWorlds, error))
		{
			return false;
		}

		error.clear();
		return true;
	};
}

// 주어진 콜라이더가 월드 중심을 기준으로 표시하는 원형인지 검사한다.
bool Is_CenteredWorldCircle(const RESOURCE& resource, const OCCURRENCE& box)
{
	return resource.eKind == KIND::COLLIDER && resource.Collider.strShape == "CIRCLE" &&
		   box.Anchor.strAnchorKind == "WORLD" && box.Anchor.strBone.empty() &&
		   std::all_of(
			   box.Transform.PositionOffset.begin(),
			   box.Transform.PositionOffset.end(),
			   [](const double v)
			   {
				   return v == 0.0;
			   }) &&
		   std::abs(box.Transform.Scale[0] - box.Transform.Scale[1]) <= .0001 &&
		   std::abs(box.Transform.Scale[0] - box.Transform.Scale[2]) <= .0001;
}

// 중심 기준 원형 콜라이더를 바닥면의 좌표·방향에 맞춰 표시한다.
void Flatten_CenteredWorldCircle(const RESOURCE& resource, const OCCURRENCE& box, float4x4_t& anchor)
{
	if (!Is_CenteredWorldCircle(resource, box))
	{
		return;
	}

	const matrix_t world = XMLoadFloat4x4(&anchor);
	const float sx = XMVectorGetX(XMVector3Length(world.r[0]));
	const float sy = XMVectorGetX(XMVector3Length(world.r[1]));
	const float sz = XMVectorGetX(XMVector3Length(world.r[2]));

	// Keep legacy nonuniform upright colliders on their existing path. The
	// gameplay publisher rejects nonuniform spinning circle sources.
	// 판단 1. 중심 원을 수평면에 놓는 보정은 세 축의 배율이 같은 양수일 때만 원래 크기를 보존한다. 비균일하거나
	// 유한하지 않은 변환은 그대로 둔다.
	if (!std::isfinite(sx) || sx <= 0.f || std::abs(sx - sy) > .0001f || std::abs(sx - sz) > .0001f)
	{
		return;
	}

	matrix_t upright = XMMatrixIdentity();
	upright.r[3] = world.r[3];
	XMStoreFloat4x4(&anchor, upright);
}

// 선형 이동 등을 가진 콜라이더 박스를 현재 밀리초 시각으로 보간한다.
OCCURRENCE Sample_ColliderGeometry(const OCCURRENCE& box, const double clockMs)
{
	auto sampled = box;

	// 판단 1. 선형 이동 콜라이더는 박스 시작부터 경과한 ms를 길이로 나눈 비율로 위치를 구한다. 구간 밖에서는 양 끝에
	// 고정하고 길이가 0이면 원래 기하를 사용한다.
	if (box.ColliderMotion.strColliderMotion == "LINEAR" && box.iDurationMs)
	{
		const double alpha = std::clamp((clockMs - box.iStartMs) / box.iDurationMs, 0.0, 1.0);

		for (size_t axis = 0u; axis < 3u; ++axis)
		{
			sampled.Transform.PositionOffset[axis] +=
				(box.ColliderMotion.ColliderEndPositionOffset[axis] - box.Transform.PositionOffset[axis]) * alpha;
			sampled.Transform.Scale[axis] +=
				(box.ColliderMotion.ColliderEndScale[axis] - box.Transform.Scale[axis]) * alpha;
		}
	}

	return sampled;
}

// 샘플된 콜라이더의 위치·크기·방향으로 편집용 와이어 표시를 구성한다.
HIT_AREA_SHAPE Collider_Wire(const RESOURCE& resource, const OCCURRENCE& box)
{
	HIT_AREA_SHAPE shape;

	// 판단 1. 박스의 반너비와 반길이에 배치 배율을 먼저 적용한다. 원통·고리와 치수의 의미가 달라 형상에 맞는 필드로
	// 와이어 표시 범위를 넘긴다.
	if (resource.Collider.strShape == "BOX")
	{
		const double halfWidth = resource.Collider.HalfExtents[0] * box.Transform.Scale[0];
		const double halfLength = resource.Collider.HalfExtents[2] * box.Transform.Scale[2];
		shape.fBoxHalfHeightM = static_cast<float>(resource.Collider.HalfExtents[1] * box.Transform.Scale[1]);
		shape.iAreaType = 2;
		shape.iAreaRange = static_cast<int32_t>((std::min)(halfLength * 200.0, 1000000000.0));
		shape.iAreaAngle = static_cast<int32_t>((std::min)(halfWidth * 200.0, 1000000000.0));
		shape.iAreaOffsetX = -shape.iAreaRange / 2;
	}
	else
	{
		shape.iAreaType = resource.Collider.strShape == "CYLINDER" ? 4 : resource.Collider.strShape == "CIRCLE" ? 1 : 3;

		if (resource.Collider.strShape == "CYLINDER")
		{
			shape.fCylinderHalfHeightM = static_cast<float>(resource.Collider.HalfExtents[1] * box.Transform.Scale[1]);
		}

		shape.iAreaRange = static_cast<int32_t>(
			(std::min)(resource.Collider.fRadiusM * (std::max)(box.Transform.Scale[0], box.Transform.Scale[2]) * 100.0,
					   1000000000.0));
		shape.iAreaAngle = static_cast<int32_t>(resource.Collider.fHalfAngleDegrees * 2.0);
		shape.iAreaInner = static_cast<int32_t>(resource.Collider.fInnerRadiusM * box.Transform.Scale[0] * 100.0);

		if (shape.iAreaType == 3 && resource.Collider.fInnerRadiusM == 0.0)
		{
			shape.fSectorRadiusXM = static_cast<float>(resource.Collider.fRadiusM * box.Transform.Scale[0]);
			shape.fSectorRadiusZM = static_cast<float>(resource.Collider.fRadiusM * box.Transform.Scale[2]);
			shape.fSectorAngleDegrees = static_cast<float>(resource.Collider.fHalfAngleDegrees * 2.0);
			shape.bReverseSector = resource.Collider.strShape == "REVERSE_SECTOR";
		}
	}

	return shape;
}

#ifdef _DEBUG

void Draw_LightWire(const LIGHT_DESC& light)
{
	// 판단 1. 방향광은 건너뛰고 그 밖의 조명은 현재 카메라의 뷰·투영으로 범위를 화면에 투영해 와이어를 그린다.
	if (light.eType == LIGHT::DIRECTIONAL)
	{
		return;
	}

	auto& game = CGameInstance::Get();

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
	const auto line = [&](fvector_t a, fvector_t b)
	{
		ImVec2 pa{}, pb{};

		if (project(a, pa) && project(b, pb))
		{
			draw->AddLine(pa, pb, IM_COL32(255, 224, 80, 220), 1.5f);
		}
	};
	const vector_t origin = XMLoadFloat4(&light.vPosition);
	const bool spot = light.eType == LIGHT::SPOT;

	for (int ring = 0; ring < (spot ? 1 : 3); ++ring)
	{
		const vector_t direction = spot        ? XMVector3Normalize(XMLoadFloat4(&light.vDirection))
								   : ring == 0 ? XMVectorSet(0.f, 1.f, 0.f, 0.f)
								   : ring == 1 ? XMVectorSet(1.f, 0.f, 0.f, 0.f)
											   : XMVectorSet(0.f, 0.f, 1.f, 0.f);
		const vector_t up = std::abs(XMVectorGetY(direction)) > .99f ? XMVectorSet(0.f, 0.f, 1.f, 0.f)
																	 : XMVectorSet(0.f, 1.f, 0.f, 0.f);
		const vector_t right = XMVector3Normalize(XMVector3Cross(direction, up));
		const vector_t forward = XMVector3Normalize(XMVector3Cross(right, direction));
		const float angle = spot ? std::acos(std::clamp(light.fSpotOuterCos, -1.f, 1.f)) : 0.f;
		const float radius = spot ? light.fRange * std::sin(angle) : light.fRange;
		const vector_t center = spot ? origin + direction * (light.fRange * std::cos(angle)) : origin;

		for (int i = 0; i < 48; ++i)
		{
			const float a = XM_2PI * float(i) / 48.f, b = XM_2PI * float(i + 1) / 48.f;
			const vector_t p = center + (right * std::cos(a) + forward * std::sin(a)) * radius;

			line(p, center + (right * std::cos(b) + forward * std::sin(b)) * radius);

			if (spot && i % 12 == 0)
			{
				line(origin, p);
			}
		}
	}
}

#endif

// 룰렛 등 현재 카드 기믹에 대응하는 표시용 카드 에셋을 찾는다.
string Card_Asset(const LostArk::Shared::PLAYER_SNAPSHOT& snapshot)
{
	// Roulette retains its overhead card; maze assignment now lives on the floor.
	const MECHANIC_CARD_SYMBOL cardSymbol = snapshot.eMechanicCardSymbol;
	const MECHANIC_CARD_COLOR cardColor = snapshot.eMechanicCardColor;
	const char* symbol = nullptr;

	// 판단 1. 카드 모양과 색은 서버 스냅샷의 독립된 값이다. 각각 실제 리소스 이름으로 대응시킨 뒤 합쳐야 동일한 무늬의
	// 다른 색을 고를 수 있다.
	switch (cardSymbol)
	{
	case MECHANIC_CARD_SYMBOL::HEART:
		symbol = "heart";
		break;
	case MECHANIC_CARD_SYMBOL::SPADE:
		symbol = "spade";
		break;
	case MECHANIC_CARD_SYMBOL::CLUB:
		symbol = "clober";
		break;
	case MECHANIC_CARD_SYMBOL::DIAMOND:
		symbol = "dia";
		break;
	default:
		return {};
	}

	const char* color = nullptr;

	switch (cardColor)
	{
	case MECHANIC_CARD_COLOR::RED:
		color = "red";
		break;
	case MECHANIC_CARD_COLOR::BLACK:
		color = "black";
		break;
	default:
		return {};
	}

	return string("boss.kouku.card.") + symbol + "." + color;
}

bool Resolve_ProductMember(
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run,
	const KOUKU_BOSS_PRESENTATION_VIEW& view,
	const LostArk::Shared::KOUKUSAYDON_BUNDLE_MEMBER_STATE*& owner)
{
	owner = nullptr;

	// 판단 1. run의 멤버 Members에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!run || !run->iRunEpoch)
	{
		return true;
	}

	const auto member = std::find_if(
		run->Members.begin(),
		run->Members.end(),
		[&](const auto& row)
		{
			return row.iBossNetEntityId == view.Snapshot.iNetEntityId;
		});

	// 판단 2. run->Members의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 true를 반환한다.
	if (member == run->Members.end())
	{
		return true;
	}

	owner = &*member;
	float bornInRunSeconds = 0.f;

	return owner->iPatternSequence == view.Snapshot.iPatternSequence &&
		   owner->eState != LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING &&
		   owner->strPatternId == view.Snapshot.strPatternId &&
		   CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			   view.Snapshot.iPatternStartTick,
			   run->iCommonStartTick,
			   30.f,
			   bornInRunSeconds);
}
NS_END
