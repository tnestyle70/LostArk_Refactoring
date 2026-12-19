#include "Effect_Presentation_Internal.h"

// 이번 프레임에 필요한 본을 모아 실제 소유자에서 기준 행렬을 구한다.
NS_BEGIN(EffectPresentationPrivate)

// 대표 호출 위치 · CEffectPresentationService::Spawn_Immediate
// 이펙트 소유자에서 루트·스킬 목표·지정 본 등 요청한 앵커의 월드 행렬을 얻는다. 소유자·본·기준 행렬이 없으면 실패 이유를 돌려준다.
bool Resolve_Anchor(
	const EFFECT_OWNER_VIEW& Owner, const string& strAnchorSlotId, float4x4_t& Out, const char** pFailureReason)
{
	const auto fail = [pFailureReason](const char* reason)
	{
		if (pFailureReason)
		{
			*pFailureReason = reason;
		}

		return false;
	};

	if (!Owner.Is_Valid())
	{
		return fail("owner expired or ownership is ambiguous");
	}

	if (!Owner.Try_Get_PresentationRoot(Out))
	{
		return fail("owner presentation root is unavailable");
	}

	if ("skill_target" == strAnchorSlotId)
	{
		return (nullptr != Owner.pCharacter && Owner.pCharacter->Try_Get_SkillTargetRoot(Out)) ||
			   fail("skill target root is unavailable");
	}

	/* Character root cues retain world units; bone anchors below follow
		   the enlarged visual. Boss root cues keep their existing scale policy. */
	if ("root" == strAnchorSlotId && nullptr != Owner.pCharacter)
	{
		return Owner.Try_Get_OwnerWorld(Out) || fail("owner world transform is unavailable");
	}

	if ("root" == strAnchorSlotId)
	{
		return true;
	}

	const shared_ptr<Engine::CModel> pModel = Owner.Get_Model();

	// 판단 1. pModel의 멤버 Has_Bone에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return fail("owner model is unavailable");
	}

	if (!pModel->Has_Bone(strAnchorSlotId.c_str()))
	{
		return fail("anchor bone is missing from owner model");
	}

	XMStoreFloat4x4(&Out, pModel->Get_BoneMatrix(strAnchorSlotId.c_str()) * XMLoadFloat4x4(&Out));

	return true;
}

// 대표 호출 위치 · CEffectPresentationService::Spawn_Immediate (반환값을 SourceAnchorRequests에 저장)
// Requests 항목을 strRuntimeAnchorSlotId 값의 오름차순으로 정렬한다.
vector<SOURCE_ANCHOR_REQUEST> Collect_SourceAnchorRequests(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	vector<SOURCE_ANCHOR_REQUEST> Requests;
	const auto AddRequest = [&Requests](SOURCE_ANCHOR_REQUEST Request)
	{
		if (Request.strRuntimeAnchorSlotId.empty() ||
			(Request.eOrientation != Client::EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW &&
			 Request.strRuntimeBoneName.empty()))
		{
			return;
		}

		const auto Existing = std::find_if(
			Requests.begin(),
			Requests.end(),
			[&Request](const SOURCE_ANCHOR_REQUEST& Value)
			{
				return Value.strRuntimeAnchorSlotId == Request.strRuntimeAnchorSlotId;
			});

		// 판단 1. Requests의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Requests에 결과를 추가한다.
		if (Existing == Requests.end())
		{
			Requests.push_back(std::move(Request));
		}
	};

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Element.ActionCueAttachment.bEnabled && Element.ActionCueAttachment.bFollow &&
			Element.ActionCueAttachment.strModelCueId.empty())
		{
			AddRequest(
				{Element.ActionCueAttachment.strRuntimeAnchorSlotId,
				 Element.ActionCueAttachment.strRuntimeBoneName,
				 Element.ActionCueAttachment.SocketLocalTransform,
				 Client::CEffectPresentationService::Requires_SourceBoneImportScaleNormalization(
					 Document.strEffectAssetId,
					 Element.ActionCueAttachment.strRuntimeAnchorSlotId),
				 Element.ActionCueAttachment.eOrientation,
				 (Document.strEffectAssetId.starts_with("effect.valtan.action.") &&
				  Document.strEffectAssetId.ends_with(".full.restore")) ||
					 ((Document.strEffectAssetId == "effect.valtan.carrier-v1.attack.four-slash.active.clip-01" ||
					   Document.strEffectAssetId == "effect.valtan.carrier-v1.attack.four-slash.active.clip-02") &&
					  Element.ActionCueAttachment.strRuntimeAnchorSlotId == "StartControl")});
		}

		for (const Client::EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
		{
			// 판단 2. 이번 순회가 찾는 이름은 "particlemodulelocationbonesocket"다. Module.strClassName가 다른 항목에는 같은 처리를 적용하지
			// 않는다.
			if (Module.strClassName != "particlemodulelocationbonesocket")
			{
				continue;
			}

			for (const Client::EFFECT_SOURCE_LITERAL_DESC& Literal : Module.Literals)
			{
				if (Client::EFFECT_SOURCE_LITERAL_KIND::STRING != Literal.eKind ||
					!Literal.strPropertyPath.starts_with("sourcelocations[") ||
					!Literal.strPropertyPath.ends_with("].bonesocketname") || Literal.strString.empty())
				{
					continue;
				}

				AddRequest({Literal.strString, Literal.strString, {}});
			}
		}
	}

	std::sort(
		Requests.begin(),
		Requests.end(),
		[](const SOURCE_ANCHOR_REQUEST& Left, const SOURCE_ANCHOR_REQUEST& Right)
		{
			return Left.strRuntimeAnchorSlotId < Right.strRuntimeAnchorSlotId;
		});

	return Requests;
}

// 호출 위치 · CEffectPresentationService::Spawn_ReconstructedArtist31470 (반환값을 SourceAnchorRequests에 저장)
// Request 항목을 Requests 끝에 추가해 수집한 순서를 보존한다.
vector<SOURCE_ANCHOR_REQUEST> Collect_ReconstructedAnchorRequests(
	const shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation)
{
	vector<SOURCE_ANCHOR_REQUEST> Requests;

	// 판단 1. pPreparation의 멤버 Get_AnchorRequests에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pPreparation || 5u != pPreparation->Get_AnchorRequests().size())
	{
		return Requests;
	}

	Requests.reserve(pPreparation->Get_AnchorRequests().size());

	// 판단 2. Requests에 넣을 값은 pPreparation->Get_AnchorRequests()의 각 항목에서 가져온다.
	for (const Client::EFFECT_RECONSTRUCTED_ANCHOR_BINDING& Binding : pPreparation->Get_AnchorRequests())
	{
		const Client::EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST& Source = Binding.Request;

		if (!Source.bFollow || Source.strRuntimeAnchorSlotId.empty() || Source.strRuntimeBoneName.empty())
		{
			Requests.clear();
			return Requests;
		}

		SOURCE_ANCHOR_REQUEST Request;
		Request.strRuntimeAnchorSlotId = Source.strRuntimeAnchorSlotId;
		Request.strRuntimeBoneName = Source.strRuntimeBoneName;
		Request.SocketLocalTransform.vPosition = {
			static_cast<f32_t>(Source.SocketLocalTransform.vPosition[0]),
			static_cast<f32_t>(Source.SocketLocalTransform.vPosition[1]),
			static_cast<f32_t>(Source.SocketLocalTransform.vPosition[2])};
		Request.SocketLocalTransform.vRotationDegrees = {
			static_cast<f32_t>(Source.SocketLocalTransform.vRotationDegrees[0]),
			static_cast<f32_t>(Source.SocketLocalTransform.vRotationDegrees[1]),
			static_cast<f32_t>(Source.SocketLocalTransform.vRotationDegrees[2])};
		Request.SocketLocalTransform.vScale = {
			static_cast<f32_t>(Source.SocketLocalTransform.vScale[0]),
			static_cast<f32_t>(Source.SocketLocalTransform.vScale[1]),
			static_cast<f32_t>(Source.SocketLocalTransform.vScale[2])};
		Request.bNormalizeSourceImportScale = true;
		Requests.push_back(std::move(Request));
	}

	return Requests;
}

// 호출 위치 · CEffectPresentationService::Synchronize_FollowAnchors (WorldScale에 Effect.vWorldScale 전달)
// Local.vRotationDegrees.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
void Resolve_SourceAnchors(
	const EFFECT_OWNER_VIEW& Owner,
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const vector<SOURCE_ANCHOR_REQUEST>& Requests,
	unordered_map<string, float4x4_t>& InOutResult)
{
	InOutResult.clear();
	InOutResult.reserve(Requests.size());

	// Camera attachments own the full scene-view basis and do not depend on
	// the character model, owner scale policy, or a bone with an empty name.
	const float4x4_t* pCameraWorld = Engine::CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

	for (const SOURCE_ANCHOR_REQUEST& Request : Requests)
	{
		if (Request.eOrientation != Client::EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW || nullptr == pCameraWorld ||
			!Is_NonDegenerateAffineMatrix(*pCameraWorld))
		{
			continue;
		}

		const auto& Local = Request.SocketLocalTransform;
		const matrix_t SocketLocal = XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
									 XMMatrixRotationRollPitchYaw(
										 XMConvertToRadians(Local.vRotationDegrees.x),
										 XMConvertToRadians(Local.vRotationDegrees.y),
										 XMConvertToRadians(Local.vRotationDegrees.z)) *
									 XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z);
		float4x4_t World{};

		XMStoreFloat4x4(&World, SocketLocal * XMLoadFloat4x4(pCameraWorld));

		if (Is_NonDegenerateAffineMatrix(World))
		{
			InOutResult.emplace(Request.strRuntimeAnchorSlotId, World);
		}
	}

	float4x4_t PresentationRoot{};
	float4x4_t EffectivePresentationRoot{};

	if (!Owner.Is_Valid() || !Owner.Try_Get_PresentationRoot(PresentationRoot) ||
		!Try_BuildCueScalePolicyAnchor(eScalePolicy, WorldScale, PresentationRoot, EffectivePresentationRoot))
	{
		return;
	}

	const shared_ptr<Engine::CModel> pModel = Owner.Get_Model();

	// 판단 1. pModel의 멤버 Has_Bone에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return;
	}

	/* Source-bone attachments replace the Effect root in playback. Build
		   them from the same effective owner basis as the cue root so a world-
		   footprint cue cannot fall back to the resized boss scale. */
	const matrix_t OwnerWorld = XMLoadFloat4x4(&EffectivePresentationRoot);
	float4x4_t ActualOwnerWorld{};
	const bool_t bHasActualOwnerWorld = Owner.Try_Get_OwnerWorld(ActualOwnerWorld);

	for (const SOURCE_ANCHOR_REQUEST& Request : Requests)
	{
		if (Request.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			continue;
		}

		if (!pModel->Has_Bone(Request.strRuntimeBoneName.c_str()))
		{
			continue;
		}

		matrix_t BoneAnchorWorld;

		// 판단 2. Client::EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW 상태에 들어온 경우의 동작은 XMStoreFloat4x4 호출로 처리한다.
		if (Request.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW)
		{
			float4x4_t RawBone{};
			float4x4_t OwnerYawAnchorWorld{};

			XMStoreFloat4x4(&RawBone, pModel->Get_BoneMatrix(Request.strRuntimeBoneName.c_str()));

			// 판단 2-1. XMLoadFloat4x4도 OwnerYawAnchorWorld를 사용하므로 먼저 Build_OwnerYawBoneAnchorWorld의 결과를 확인한다. 이
			// 항목은 건너뛴다.
			if (!bHasActualOwnerWorld || !Client::CEffectPlayback::Build_OwnerYawBoneAnchorWorld(
											 RawBone,
											 PresentationRoot,
											 ActualOwnerWorld,
											 OwnerYawAnchorWorld))
			{
				continue;
			}

			BoneAnchorWorld = XMLoadFloat4x4(&OwnerYawAnchorWorld);
		}
		else if (Request.eOrientation != Client::EFFECT_ATTACHMENT_ORIENTATION::BONE)
		{
			continue;
		}
		else if (Request.bNormalizeSourceImportScale)
		{
			Client::EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;

			XMStoreFloat4x4(&AnchorBuild.RawBone, pModel->Get_BoneMatrix(Request.strRuntimeBoneName.c_str()));
			XMStoreFloat4x4(&AnchorBuild.OwnerWorld, OwnerWorld);
			float4x4_t NormalizedBoneAnchorWorld{};

			// The installed normal body retains a 0.01 combined basis;
			// the measured ghost body already has a unit basis. Only
			// this source-action family admits the latter unchanged.
			if (Request.bAllowMeasuredUnitSourceBasis &&
				Has_ExpectedArtistSourceBoneCombinedScale(AnchorBuild.RawBone, 1.f))
			{
				XMStoreFloat4x4(&NormalizedBoneAnchorWorld, XMLoadFloat4x4(&AnchorBuild.RawBone) * OwnerWorld);
			}
			else if (!Client::CEffectPresentationService::Build_SourceBoneAnchorWorld(
						 AnchorBuild,
						 NormalizedBoneAnchorWorld))
			{
				continue;
			}

			BoneAnchorWorld = XMLoadFloat4x4(&NormalizedBoneAnchorWorld);
		}
		else
		{
			BoneAnchorWorld = pModel->Get_BoneMatrix(Request.strRuntimeBoneName.c_str()) * OwnerWorld;
		}

		const Client::EFFECT_TRANSFORM_DESC& Local = Request.SocketLocalTransform;
		const matrix_t SocketLocal = XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
									 XMMatrixRotationRollPitchYaw(
										 XMConvertToRadians(Local.vRotationDegrees.x),
										 XMConvertToRadians(Local.vRotationDegrees.y),
										 XMConvertToRadians(Local.vRotationDegrees.z)) *
									 XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z);
		float4x4_t World{};

		XMStoreFloat4x4(&World, SocketLocal * BoneAnchorWorld);

		if ((Request.bNormalizeSourceImportScale ||
			 Request.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW) &&
			!Is_NonDegenerateAffineMatrix(World))
		{
			continue;
		}

		InOutResult.emplace(Request.strRuntimeAnchorSlotId, World);
	}
}

NS_END
