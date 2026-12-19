// 세이튼 모자·망치의 몸체 포즈를 동기화하고 모자를 그리며 World 대체 부품에 따른 원래 부품의 표시를 관리한다.

#include "KoukuSaydonPresentationPartsService.h"
#include "Client_StdDefines.h"
#include "ActorCatalog.h"
#include "DeferredMaterialRenderUtils.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"
#include "Shader.h"
#include "WorldSequenceObject.h"

NS_BEGIN(Client)
// KoukuSaydonPresentationPartsService.cpp의 CKoukuSaydonPresentationPartsService::Is_SaydonHammerSuppressed에서 body·object 값을 읽는다.
struct SAYDON_WEAPON_REPLACEMENT
{
	weak_ptr<Engine::CModel> body;
	weak_ptr<CWorldSequenceObject> object;
};
// KoukuSaydonPresentationPartsService.cpp의 CKoukuSaydonPresentationPartsService::Is_SaydonHatSuppressed에서 body·object 값을 읽는다.
struct SAYDON_HAT_REPLACEMENT
{
	weak_ptr<Engine::CModel> body;
	weak_ptr<CWorldSequenceObject> object;
};
NS_END

// WORLD 샘플링과 무기 렌더링은 presentation thread에서 실행된다.
// 등록의 실제 소유자는 WORLD 오브젝트이며 이 목록은 수명을 연장하지 않는다.
static vector<weak_ptr<const Client::SAYDON_WEAPON_REPLACEMENT>> g_SaydonWeaponReplacements;
static vector<weak_ptr<const Client::SAYDON_HAT_REPLACEMENT>> g_SaydonHatReplacements;

// 호출 위치 · CKoukuSaydonPresentationPartsService::Synchronize_SaydonHammerPose
// 세이돈 몸체의 재생 상태에 맞는 부착 무기용 클립을 결정한다.
static string Resolve_SaydonWeaponClip(const string_view bodyClip)
{
	if (bodyClip == "rpct00_att_battle_17_01")
	{
		return "wp_mn_rpct_05_sk.ao_att_battle_17_01";
	}

	constexpr string_view giantPrefix = "mn_rpct_06_sk.ao_";

	// 판단 1. 세이튼 무기는 몸체와 클립 이름 체계가 다르다. 알려진 몸체 이름과 접두어만 무기 클립으로 바꾸고 대응할 수
	// 없는 애니메이션은 빈 값으로 돌려준다.
	if (!bodyClip.starts_with(giantPrefix))
	{
		return {};
	}

	string suffix(bodyClip.substr(giantPrefix.size()));

	if (suffix.starts_with("att_battle_1_") || suffix.starts_with("att_battle_3_"))
	{
		suffix.insert(11u, "0");
	}

	return "wprpct06_" + suffix;
}

NS_BEGIN(Client)

HRESULT CKoukuSaydonPresentationPartsService::Prepare_SaydonHat(
	ComPtr<ID3D11Device> device,
	ComPtr<ID3D11DeviceContext> context,
	const shared_ptr<Engine::CModel>& body,
	shared_ptr<Engine::CModel>& outHat)
{
	// 판단 1. body의 멤버 Get_NumMeshes에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!body)
	{
		return E_INVALIDARG;
	}

	bool saydonMaterial = false;

	for (uint32_t mesh = 0; mesh < body->Get_NumMeshes(); ++mesh)
	{
		saydonMaterial |= body->Get_MaterialName(mesh) == "mn_rpct_05_mi";
	}

	if (!saydonMaterial || !body->Has_Bone("bip001-head") || !body->Has_Bone("b_wp_1") || !body->Has_Bone("b_wp_2"))
	{
		return S_FALSE;
	}

	Engine::MODEL_ASSET_LOAD_DESC load;
	string status;

	// 판단 2. Engine::CModel::Create도 load를 사용하므로 먼저 Build_ModelLoadDescription의 결과를 확인한다. 이 경우에는 E_FAIL를
	// 반환한다.
	if (!CActorCatalog::Build_ModelLoadDescription(
			"Character/KoukuSaton/WP_MN_RPCT_08/wp_mn_rpct_08_1_sk.wmodel",
			load,
			status))
	{
		OutputDebugStringA(("[SaydonHat] Native material preparation failed: " + status + "\n").c_str());
		return E_FAIL;
	}

	// 이 머리 전용 메시에는 원본 wp_3_1 배치가 포함되어 있다. WModel의 import basis 100을
	// .01로 한 번 제거한 다음 소유자 몸체의 1.7 basis가 적용되도록 한다.
	auto prototype = Engine::CModel::Create(device, context, MODEL::ANIM, load, XMMatrixScaling(.01f, .01f, .01f));

	// 판단 3. prototype의 멤버 Clone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!prototype || prototype->Get_NumMeshes() != 1u)
	{
		return E_FAIL;
	}

	auto staged = std::dynamic_pointer_cast<Engine::CModel>(prototype->Clone(nullptr));

	if (!staged)
	{
		return E_FAIL;
	}

	staged->Set_AnimPaused(true);
	staged->Refresh_BoneCombinedMatrices();
	outHat = std::move(staged);

	return S_OK;
}

void CKoukuSaydonPresentationPartsService::Track_SaydonHatReplacement(
	shared_ptr<const SAYDON_HAT_REPLACEMENT>& registration,
	const shared_ptr<Engine::CModel>& body,
	const shared_ptr<CWorldSequenceObject>& object)
{
	// 판단 1. 모자 대체용 몸체·오브젝트의 약한 참조 등록을 갱신하고 어느 한쪽이 없으면 비운다.
	if (!body || !object)
	{
		registration.reset();
		return;
	}

	if (registration && registration->body.lock() == body && registration->object.lock() == object)
	{
		return;
	}

	registration.reset();
	std::erase_if(
		g_SaydonHatReplacements,
		[](const auto& value)
		{
			return value.expired();
		});

	auto staged = std::make_shared<const SAYDON_HAT_REPLACEMENT>(SAYDON_HAT_REPLACEMENT{body, object});
	g_SaydonHatReplacements.push_back(staged);
	registration = std::move(staged);
}

// 현재 몸체에서 원래 모자 표시를 억제해야 하는지 대체 등록 상태를 조회한다.
bool_t CKoukuSaydonPresentationPartsService::Is_SaydonHatSuppressed(const shared_ptr<Engine::CModel>& body)
{
	std::erase_if(
		g_SaydonHatReplacements,
		[](const auto& value)
		{
			return value.expired();
		});

	if (!body)
	{
		return false;
	}

	// 판단 1. g_SaydonHatReplacements의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& value : g_SaydonHatReplacements)
	{
		// 판단 1-1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto replacement = value.lock(); replacement && replacement->body.lock() == body)
		{
			if (const auto object = replacement->object.lock(); object && object->Is_Visible())
			{
				return true;
			}
		}
	}

	return false;
}

// 대체용 모자를 배치할 월드 변환을 찾았을 때만 출력 행렬을 전달한다.
bool_t CKoukuSaydonPresentationPartsService::Try_GetSaydonHatWorld(
	const shared_ptr<Engine::CModel>& body, const float4x4_t& bodyWorld, float4x4_t& outWorld)
{
	// 판단 1. body의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!body || !body->Has_Bone("bip001-head") || Is_SaydonHatSuppressed(body))
	{
		return false;
	}

	XMStoreFloat4x4(&outWorld, body->Get_BoneMatrix("bip001-head") * XMLoadFloat4x4(&bodyWorld));

	return true;
}

// 호출 위치 · CBody_KoukuSaydon::Render(Body_KoukuSaydon.cpp)
HRESULT CKoukuSaydonPresentationPartsService::Render_SaydonHat(
	const shared_ptr<Engine::CModel>& body,
	const shared_ptr<Engine::CModel>& hat,
	const shared_ptr<Engine::CShader>& shader,
	const float4x4_t& bodyWorld,
	const uint32_t pass,
	const bool_t nativeBinaryBasePass,
	const bool_t shadow,
	const DEFERRED_EMISSIVE_OVERRIDE* combatPresentation)
{
	// 판단 1. hat의 멤버 Get_NumMeshes에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!hat || Is_SaydonHatSuppressed(body))
	{
		return S_OK;
	}

	// 판단 2. shader의 멤버 Bind_Matrix에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!shader)
	{
		return E_FAIL;
	}

	float4x4_t world;

	// 판단 3. shader->Bind_Matrix도 world를 사용하므로 먼저 Try_GetSaydonHatWorld의 결과를 확인한다. 이 경우에는 E_FAIL를 반환한다.
	if (!Try_GetSaydonHatWorld(body, bodyWorld, world))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_Matrix("g_WorldMatrix", &world)))
	{
		return E_FAIL;
	}

	HRESULT result = S_OK;

	for (uint32_t mesh = 0; mesh < hat->Get_NumMeshes(); ++mesh)
	{
		const HRESULT material = shadow ? hat->Bind_Material(shader, "g_DiffuseTexture", mesh, aiTextureType_DIFFUSE, 0)
										: Bind_DeferredMaterialInputs(
											  *hat,
											  shader,
											  mesh,
											  {},
											  combatPresentation,
											  nullptr,
											  nativeBinaryBasePass);

		if (FAILED(material) || FAILED(hat->Bind_BoneMatrices(shader, "g_BoneMatrices", mesh)) ||
			FAILED(shader->Begin(pass)) || FAILED(hat->Render(mesh)))
		{
			result = E_FAIL;
			break;
		}

		if (!shadow && pass == 0u && nativeBinaryBasePass)
		{
			(void)Render_CombatHoverMesh(*hat, shader, mesh, combatPresentation, true);
		}
	}

	// 뒤에 그리는 무기·외곽선·부품은 모자 본이 아닌 원래 몸체 root를 받아야 한다.
	const HRESULT restored = shader->Bind_Matrix("g_WorldMatrix", &bodyWorld);

	return FAILED(result) ? result : restored;
}

void CKoukuSaydonPresentationPartsService::Track_SaydonWeaponReplacement(
	shared_ptr<const SAYDON_WEAPON_REPLACEMENT>& registration,
	const shared_ptr<Engine::CModel>& body,
	const shared_ptr<CWorldSequenceObject>& object)
{
	if (!body || !object)
	{
		registration.reset();
		return;
	}

	// 판단 1. 같은 몸체와 같은 무기 객체를 이미 추적하면 교체를 다시 등록하지 않는다. 두 참조 중 하나라도 달라져야 새
	// 부착 대상을 기록한다.
	if (registration && registration->body.lock() == body && registration->object.lock() == object)
	{
		return;
	}

	registration.reset();
	std::erase_if(
		g_SaydonWeaponReplacements,
		[](const auto& value)
		{
			return value.expired();
		});

	auto replacement = std::make_shared<const SAYDON_WEAPON_REPLACEMENT>(SAYDON_WEAPON_REPLACEMENT{body, object});
	g_SaydonWeaponReplacements.push_back(replacement);
	registration = std::move(replacement);
}

// 세이돈 망치의 원래 표시를 억제할 부착 상태인지 확인한다.
bool_t CKoukuSaydonPresentationPartsService::Is_SaydonHammerSuppressed(const shared_ptr<Engine::CModel>& body)
{
	std::erase_if(
		g_SaydonWeaponReplacements,
		[](const auto& value)
		{
			return value.expired();
		});

	if (!body)
	{
		return false;
	}

	// 판단 1. g_SaydonWeaponReplacements의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& value : g_SaydonWeaponReplacements)
	{
		// 판단 1-1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto replacement = value.lock(); replacement && replacement->body.lock() == body)
		{
			if (const auto object = replacement->object.lock(); object && object->Is_Visible())
			{
				return true;
			}
		}
	}

	return false;
}

void CKoukuSaydonPresentationPartsService::Synchronize_SaydonHammerPose(
	const shared_ptr<Engine::CModel>& body,
	const shared_ptr<Engine::CModel>& weapon,
	const vector<float4x4_t>& restPose)
{
	if (!body || !weapon)
	{
		return;
	}

	// 판단 1. 몸체가 블렌드 중이면 그 전환 자세를 먼저 확인한다. 대응하는 무기 클립을 찾은 뒤에만 무기 자세를 맞춰
	// 이름이 없는 무기를 임의의 프레임으로 보내지 않는다.
	if (const auto* transition = body->Get_AnimationTransitionPose())
	{
		const auto mapClip = [&](uint32_t bodyIndex, float bodyTicks, uint32_t& weaponIndex, float& weaponTicks)
		{
			weaponIndex = UINT32_MAX;
			weaponTicks = 0.f;

			const char* bodyName = body->Get_AnimationName(bodyIndex);

			if (!bodyName)
			{
				return;
			}

			const string clip = Resolve_SaydonWeaponClip(bodyName);

			if (clip.empty())
			{
				return;
			}

			for (uint32_t i = 0; i < weapon->Get_NumAnimations(); ++i)
			{
				if (clip != weapon->Get_AnimationName(i))
				{
					continue;
				}

				float cursor = 0.f, end = 0.f;
				const float bodyTps = body->Get_AnimationTickPerSecond(bodyIndex);

				if (bodyTps <= 0.f || !weapon->Get_AnimationProgress(i, cursor, end))
				{
					return;
				}

				weaponIndex = i;
				weaponTicks = (std::min)(end, bodyTicks / bodyTps * weapon->Get_AnimationTickPerSecond(i));
				return;
			}
		};
		Engine::CModel::ANIMATION_TRANSITION_POSE pose = *transition;

		mapClip(transition->sourceIndex, transition->sourceTicks, pose.sourceIndex, pose.sourceTicks);
		mapClip(transition->targetIndex, transition->targetTicks, pose.targetIndex, pose.targetTicks);
		weapon->Set_AnimPaused(true);
		(void)weapon->Set_AnimationTransitionPose(pose);
		return;
	}

	weapon->Clear_AnimationTransitionPose();

	const auto bodyIndex = body->Get_CurrentAnimIndex();
	const char* bodyName = body->Get_AnimationName(bodyIndex);
	const string weaponClip = bodyName ? Resolve_SaydonWeaponClip(bodyName) : string{};
	uint32_t weaponIndex = 0u;

	for (; weaponIndex < weapon->Get_NumAnimations(); ++weaponIndex)
	{
		if (const char* name = weapon->Get_AnimationName(weaponIndex); name && weaponClip == name)
		{
			break;
		}
	}

	f32_t bodyPosition = 0.f, bodyDuration = 0.f, weaponPosition = 0.f, weaponDuration = 0.f;
	const f32_t bodyTps = body->Get_AnimationTickPerSecond(bodyIndex);
	const f32_t weaponTps = weapon->Get_AnimationTickPerSecond(weaponIndex);
	const bool mapped = weaponIndex < weapon->Get_NumAnimations() &&
						body->Get_AnimationProgress(bodyIndex, bodyPosition, bodyDuration) &&
						weapon->Get_AnimationProgress(weaponIndex, weaponPosition, weaponDuration) &&
						std::isfinite(bodyTps) && bodyTps > 0.f && std::isfinite(weaponTps) && weaponTps > 0.f;

	weapon->Set_AnimPaused(true);

	if (mapped)
	{
		if (weapon->Get_CurrentAnimIndex() != weaponIndex || weapon->Is_AnimLoop())
		{
			(void)weapon->Start_Animation(weaponIndex, false);
		}

		(void)weapon->Set_AnimTrackPosition(
			weaponIndex,
			std::clamp(bodyPosition / bodyTps * weaponTps, 0.f, weaponDuration));
		weapon->Set_AnimPaused(true);
		weapon->Update_Animation(0.f);
	}
	else
	{
		for (uint32_t i = 0u; i < restPose.size(); ++i)
		{
			(void)weapon->Set_BoneLocalMatrix(i, XMLoadFloat4x4(&restPose[i]));
		}

		weapon->Refresh_BoneCombinedMatrices();
	}
}

NS_END
