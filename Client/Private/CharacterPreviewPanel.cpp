#include "imgui.h"
#include "Client_StdDefines.h"
#include "CharacterPreviewPanel.h"
#include "AnimationPreviewAssets.h"
#include "Loading_CharacterBoneAnimation.h"
#include "AnimationTargetService.h"
#include "ActorCatalog.h"
#include "Character.h"
#include "CompositionAnimationResource.h"
#include "GameInstance.h"
#include "Level_ValtanArena.h"
#include "Level_KoukuSaydonArena.h"
#include "Loading_BossKoukuSaydon.h"
#include "Model.h"
#include "KoukuSaydon.h"
#include "KoukuSaydonPresentationPartsService.h"
#include "Part_Body.h"
#include "Part_Equipment.h"
#include "Loading_Character.h"
#include "PlayableCharacterPreviewContract.h"
#include "RuntimeAssetRoot.h"
#include "Transform.h"
#include "Valtan.h"
#include "Loading_BossValtan.h"
#include <bit>

// 대표 호출 위치 · CCharacterPreviewPanel::Select_Asset
// model->Get_AnimationName에 index를 인자로 전달한다.
static bool Has_RequiredPreviewClip(const shared_ptr<Engine::CModel>& model, const char* clip)
{
	if (!clip || !*clip)
	{
		return true;
	}

	// 판단 1. model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!model)
	{
		return false;
	}

	uint32_t matches = 0u;

	// 판단 2. 순회 중 조건을 만족한 항목은 false로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 matches == 1u이다.
	for (uint32_t index = 0u; index < model->Get_NumAnimations(); ++index)
	{
		const auto* name = model->Get_AnimationName(index);

		if (!name || string_view(name) != clip)
		{
			continue;
		}

		float position = 0.f, duration = 0.f;
		const float rate = model->Get_AnimationTickPerSecond(index);

		// 판단 2-1. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!model->Get_AnimationProgress(index, position, duration) || !std::isfinite(duration) || duration <= 0.f ||
			!std::isfinite(rate) || rate <= 0.f || duration / rate > 600.f)
		{
			return false;
		}

		++matches;
	}

	return matches == 1u;
}

// 대표 호출 위치 · CCharacterPreviewPanel::Select_Asset (asset에 asset.pAssetName 전달)
static const char* Resolve_KoukuPreviewArchetype(const string_view asset)
{
	// 같은 모델을 쓰는 G1/G3도 현재 관문의 실제 archetype으로 preview 재질·무기·기본 배율을 고른다.
	if (const auto* arena = Client::CLevel_KoukuSaydonArena::Get_Active())
	{
		const auto gate = arena->Get_ActiveDebugGate();
		const auto& gates = Client::CLevel_KoukuSaydonArena::Get_DebugGates();

		// 판단 1. gate를 gates의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (gate < gates.size() && nullptr != gates[gate].pHudFocusArchetypeId)
		{
			if (const auto* boss = Client::CActorCatalog::Find_Boss(gates[gate].pHudFocusArchetypeId))
			{
				if (std::filesystem::path(boss->bodyModel).stem().string() == asset)
				{
					return gates[gate].pHudFocusArchetypeId;
				}
			}
		}
	}

	// MN_RPCT_00은 별도 원본 reference다. 실제 보스의 05 무기와 배율을 섞지 않는다.
	if (asset == "MN_RPCT_06")
	{
		return "BOSS_KOUKUSAYDON_G2_BIG_SAYDON";
	}

	if (asset == "MN_RPCZ_00")
	{
		return "BOSS_KOUKUSAYDON_G2_KOUKU";
	}

	if (asset == "MN_RPCT_05")
	{
		return "BOSS_KOUKUSAYDON_G3_SAYDON";
	}

	return nullptr;
}

// 대표 호출 위치 · CCharacterPreviewPanel::Synchronize_PreviewWeapon (반환값을 scale에 저장)
// asset의 fPreviewScale·pAssetName 값을 입력으로 사용한다.
static f32_t Resolve_KoukuPreviewBodyMultiplier(const Client::ANIMATION_PREVIEW_ASSET* asset, const f32_t fallback)
{
	const char* archetype = nullptr == asset ? nullptr : Resolve_KoukuPreviewArchetype(asset->pAssetName);

	if (nullptr == archetype)
	{
		return fallback;
	}

	const auto* boss = Client::CActorCatalog::Find_Boss(archetype);

	// 판단 1. boss->bodyModelPreScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == boss || !std::isfinite(boss->bodyModelPreScale) || boss->bodyModelPreScale <= 0.f ||
		asset->fPreviewScale <= 0.f)
	{
		return fallback;
	}

	f32_t liveMultiplier = 1.f;
#ifdef _DEBUG
	if (const auto* arena = Client::CLevel_KoukuSaydonArena::Get_Active())
	{
		if (const auto npc = arena->Debug_FindArenaBoss(archetype))
		{
			liveMultiplier = npc->Get_DebugPresentationScale();
		}
	}
#endif
	return boss->bodyModelPreScale / asset->fPreviewScale * liveMultiplier;
}

// 대표 호출 위치 · CCharacterPreviewPanel::Select_Asset
// 0.f 값을 인자 yawDegrees에 기록한다.
static bool_t Try_ResolveRaidPreviewPlacement(
	const uint32_t currentLevel, float3_t& position, f32_t& yawDegrees, string& status)
{
	yawDegrees = 0.f;

	if (currentLevel == ETOUI(LEVEL::VALTAN_ARENA))
	{
		const auto* arena = Client::CLevel_ValtanArena::Get_Active();

		// 판단 1. arena의 참조를 얻은 경우에만 멤버 Try_Get_AuthoringPreviewPlacement에 접근한다.
		if (nullptr != arena)
		{
			return arena->Try_Get_AuthoringPreviewPlacement(position, yawDegrees, status);
		}
	}
	else if (currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		const auto* arena = Client::CLevel_KoukuSaydonArena::Get_Active();

		if (nullptr != arena)
		{
			return arena->Try_Get_AuthoringPreviewPlacement(position, status);
		}
	}

	status = "active raid arena placement owner is unavailable";

	return false;
}

// Select_AnimationResource와 Select_TargetVehicle가 고른 모델·애니메이션의 ID, 경로와 원형 태그를 소유한다. value가 사용하는 문자열의 저장 공간도 이 객체에 있다.
struct Client::CCharacterPreviewPanel::OWNED_PREVIEW_ASSET final
{
	ANIMATION_PREVIEW_ASSET value;
	string id, label, asset, model, donor;
	wstring tag;
};

NS_BEGIN(Client)
// m_PreparedGenericPreviewAssetIds에 보관한 항목을 비운다. Release에 false를 인자로 전달한다.
void CCharacterPreviewPanel::On_LevelChanged()
{
	Release(false);
	m_iPreparedGenericPreviewLevelIndex = UINT32_MAX;
	m_PreparedGenericPreviewAssetIds.clear();
}

// 직접 호출 · CAnimation_Tool::Render(Animation_Tool.cpp)
// 화면의 “Scene Character” 항목의 입력 분기에서 Release를 호출해 편집 명령을 적용한다.
void CCharacterPreviewPanel::Render_Selector(
	const bool_t isLocked, const string& strLockReason, const bool_t includePreviewOnlyTargets)
{
	ImGui::SeparatorText("Target");
	bool_t isSessionLocked = false;
	const string* pSessionLockReason = nullptr;

	for (size_t i = 0u; i < m_SessionLocks.size(); ++i)
	{
		if (!m_SessionLocks[i])
		{
			continue;
		}

		isSessionLocked = true;

		if (nullptr == pSessionLockReason)
		{
			pSessionLockReason = &m_SessionLockReasons[i];
		}
	}

	const bool_t isSelectionLocked = isLocked || isSessionLocked;
	const string& effectiveLockReason = nullptr != pSessionLockReason ? *pSessionLockReason : strLockReason;
	ImGui::BeginDisabled(isSelectionLocked);

	const bool_t sceneSelected = m_pPreviewObject.expired();

	// 판단 1. ‘Scene Character’에 선택 입력이 들어온 프레임에만 Release을 호출한다.
	if (ImGui::Selectable("Scene Character", sceneSelected))
	{
		Release(true);
	}

	for (const ANIMATION_PREVIEW_ASSET& asset : ANIMATION_PREVIEW_ASSETS)
	{
		if (!includePreviewOnlyTargets && !asset.bPlayableClassBody)
		{
			continue;
		}

		ImGui::PushID(asset.pId);

		const bool_t isSelected = !m_pPreviewObject.expired() && m_pPreviewAsset == &asset;

		if (ImGui::Selectable(asset.pLabel, isSelected) && !isSelected)
		{
			Select_Asset(asset);
		}

		ImGui::PopID();
	}

	ImGui::EndDisabled();

	if (isSelectionLocked && !effectiveLockReason.empty())
	{
		ImGui::TextDisabled("%s", effectiveLockReason.c_str());
	}

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}

	ImGui::Separator();
}

void CCharacterPreviewPanel::Refresh_Level()
{
	const auto resetPreparedGenericAssets = [this]()
	{
		m_iPreparedGenericPreviewLevelIndex = UINT32_MAX;
		m_PreparedGenericPreviewAssetIds.clear();
	};
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	// 판단 1. currentLevel 값이 m_iPreviewLevelIndex와 같은 경우 이 단계에서 반환한다. m_pPreviewObject에 보관한 참조를 해제한다. CAnimationTargetService가 관리하는 상태의 정리를 Clear_Preview에 맡긴다.
	if (UINT32_MAX != m_iPreparedGenericPreviewLevelIndex && currentLevel != m_iPreparedGenericPreviewLevelIndex)
	{
		resetPreparedGenericAssets();
	}

	const shared_ptr<CGameObject> previewObject = m_pPreviewObject.lock();

	if (nullptr == previewObject)
	{
		if (nullptr != m_pPreviewAsset || UINT32_MAX != m_iPreviewLevelIndex)
		{
			CAnimationTargetService::Clear_Preview();
			resetPreparedGenericAssets();
		}

		m_pPreviewObject.reset();
		m_pPreviewAsset = nullptr;
		m_iPreviewLevelIndex = UINT32_MAX;
		return;
	}

	if (currentLevel == m_iPreviewLevelIndex)
	{
		return;
	}

	CAnimationTargetService::Clear_Preview();
	resetPreparedGenericAssets();
	m_pPreviewObject.reset();
	m_pPreviewAsset = nullptr;
	m_iPreviewLevelIndex = UINT32_MAX;
}

// 직접 호출 · CAnimation_Tool::Render(Animation_Tool.cpp)
// eOwner 값이 CHARACTER_PREVIEW_LOCK_OWNER::END 이상인 경우 이 단계에서 반환한다.
void CCharacterPreviewPanel::Set_SessionLock(
	const CHARACTER_PREVIEW_LOCK_OWNER eOwner, const bool_t isLocked, string strReason)
{
	if (eOwner >= CHARACTER_PREVIEW_LOCK_OWNER::END)
	{
		return;
	}

	const size_t index = ETOI(eOwner);

	m_SessionLocks[index] = isLocked;
	m_SessionLockReasons[index] = isLocked ? std::move(strReason) : string{};
}

bool_t CCharacterPreviewPanel::Select_TargetAsset(const string& strAnimationAssetName, const char* requiredClip)
{
	// 판단 1. 저장 sequence에는 stable target ID만 남는다. 재열 때 최신 World 정본의 model/donor/단위를 다시 해석한다.
	if (strAnimationAssetName.starts_with("WorldObject:"))
	{
		vector<COMPOSITION_ANIMATION_RESOURCE> library;
		string status;
		(void)Read_CompositionAnimationResources(library, status);

		const auto found = std::find_if(
			library.begin(),
			library.end(),
			[&](const auto& row)
			{
				return row.strTargetAssetName == strAnimationAssetName && !row.strRuntimeClip.empty() &&
					   (!requiredClip || row.strRuntimeClip == requiredClip);
			});

		// 판단 1-1. library의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (found == library.end())
		{
			m_Status = "World Object native model is unavailable: " + status;
			return false;
		}

		return Select_AnimationResource(*found);
	}

	if (strAnimationAssetName.starts_with("Vehicle_"))
	{
		try
		{
			const auto suffix = strAnimationAssetName.substr(8u);
			size_t consumed = 0u;
			const auto id = std::stoul(suffix, &consumed);

			if (consumed != suffix.size() || id == 0u || id > UINT32_MAX)
			{
				return false;
			}

			return Select_TargetVehicle(static_cast<uint32_t>(id), requiredClip);
		}
		catch (...)
		{
			m_Status = "Invalid vehicle target identity";
			return false;
		}
	}

	// 판단 2. 빈 이름로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strAnimationAssetName.empty())
	{
		m_Status = "Preview target asset name is empty.";
		return false;
	}

	const auto asset = std::find_if(
		ANIMATION_PREVIEW_ASSETS.begin(),
		ANIMATION_PREVIEW_ASSETS.end(),
		[&strAnimationAssetName](const ANIMATION_PREVIEW_ASSET& candidate)
		{
			return strAnimationAssetName == candidate.pAssetName;
		});

	// 판단 3. ANIMATION_PREVIEW_ASSETS의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (asset == ANIMATION_PREVIEW_ASSETS.end())
	{
		m_Status = "Preview target is not admitted: " + strAnimationAssetName;
		return false;
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (nullptr != m_pPreviewAsset && strAnimationAssetName == m_pPreviewAsset->pAssetName &&
		!m_pPreviewObject.expired() && m_iPreviewLevelIndex == currentLevel)
	{
		if (!Has_RequiredPreviewClip(CAnimationTargetService::Resolve_Model(), requiredClip))
		{
			m_Status = "The selected native clip is unavailable; previous target preserved.";
			return false;
		}

		const bool_t raidCompositionPreview =
			(currentLevel == ETOUI(LEVEL::VALTAN_ARENA) || currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA)) &&
			Is_CompositionAnimationTargetAsset(strAnimationAssetName);

		if (!raidCompositionPreview)
		{
			return true;
		}

		// Recenter an existing clone using the level's replication owner too;
		// AnimationTargetService's optional scene binding is not a raid roster.
		float3_t placement{};
		f32_t placementYawDegrees = 0.f;
		string placementSource;

		// 판단 4. XMConvertToRadians도 placementYawDegrees를 사용하므로 먼저 Try_ResolveRaidPreviewPlacement의 결과를
		// 확인한다. 이 경우에는 false를 반환한다.
		if (!Try_ResolveRaidPreviewPlacement(currentLevel, placement, placementYawDegrees, placementSource))
		{
			m_Status = "Arena preview placement unavailable: " + placementSource + ".";
			return false;
		}

		const shared_ptr<CValtan> previewBoss = dynamic_pointer_cast<CValtan>(m_pPreviewObject.lock());

		if (nullptr != previewBoss && nullptr != previewBoss->Get_Transform())
		{
			const matrix_t previous = XMLoadFloat4x4(previewBoss->Get_Transform()->Get_WorldMatrixPtr());
			const float3_t scale(
				XMVectorGetX(XMVector3Length(previous.r[0])),
				XMVectorGetX(XMVector3Length(previous.r[1])),
				XMVectorGetX(XMVector3Length(previous.r[2])));
			matrix_t world = XMMatrixRotationY(XMConvertToRadians(placementYawDegrees));
			world.r[0] *= scale.x;
			world.r[1] *= scale.y;
			world.r[2] *= scale.z;
			world.r[3] = XMVectorSet(placement.x, placement.y, placement.z, 1.f);
			previewBoss->Get_Transform()->Set_State(STATE::RIGHT, world.r[0]);
			previewBoss->Get_Transform()->Set_State(STATE::UP, world.r[1]);
			previewBoss->Get_Transform()->Set_State(STATE::LOOK, world.r[2]);
			previewBoss->Get_Transform()->Set_State(STATE::POSITION, world.r[3]);
		}
		// 판단 5. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		else if (
			const auto previewCharacter = dynamic_pointer_cast<CCharacter>(m_pPreviewObject.lock());
			previewCharacter && previewCharacter->Get_Transform())
		{
			previewCharacter->Get_Transform()->Set_State(STATE::POSITION, XMVectorSetW(XMLoadFloat3(&placement), 1.f));
			CAnimationTargetService::Bind_Preview(previewCharacter);
		}
		else
		{
			const shared_ptr<CPart_Body> body = dynamic_pointer_cast<CPart_Body>(m_pPreviewObject.lock());

			// 판단 5-1. body의 멤버 Get_Model에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == body || nullptr == body->Get_Model())
			{
				m_Status = "Arena preview body is unavailable.";
				return false;
			}

			float4x4_t& root = m_PreviewParentMatrices[m_iPreviewParentMatrixIndex];

			XMStoreFloat4x4(
				&root,
				XMMatrixRotationY(XMConvertToRadians(placementYawDegrees)) *
					XMMatrixTranslation(placement.x, placement.y, placement.z));
			m_PreviewUnscaledParentMatrix = root;
			m_PreviewRootMotionOffset = {};
			CAnimationTargetService::Bind_Preview(body->Get_Model(), asset->pAssetName, root);
		}

		m_Status =
			"Target=LOCAL ARENA PREVIEW | anchor=" + placementSource + " | collision=OFF | Server boss=UNCHANGED.";
		return true;
	}

	for (size_t i = 0u; i < m_SessionLocks.size(); ++i)
	{
		if (!m_SessionLocks[i])
		{
			continue;
		}

		m_Status = m_SessionLockReasons[i].empty() ? "Preview target change is locked by an unsaved authoring document."
												   : m_SessionLockReasons[i];
		return false;
	}

	return Select_Asset(*asset, requiredClip);
}

// candidate의 내용을 m_DynamicPreviewAsset로 이동해 보관한다. 입력 requiredClip를 Select_Asset에 전달한다.
bool_t CCharacterPreviewPanel::Select_TargetVehicle(uint32_t vehicleId, const char* requiredClip)
{
	const auto* vehicle = CActorCatalog::Find_Vehicle(vehicleId);

	// 판단 1. vehicle의 멤버 archetypeId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!vehicle || vehicle->runtimeStatus != "supported")
	{
		m_Status = "The selected vehicle is not admitted in VehicleCatalog";
		return false;
	}

	const auto assetName = "Vehicle_" + std::to_string(vehicleId);

	if (m_pPreviewAsset && assetName == m_pPreviewAsset->pAssetName && !m_pPreviewObject.expired() &&
		m_iPreviewLevelIndex == CGameInstance::Get().Get_CurrentLevelID())
	{
		const bool valid = Has_RequiredPreviewClip(CAnimationTargetService::Resolve_Model(), requiredClip);

		if (!valid)
		{
			m_Status = "The selected vehicle clip is unavailable; previous target preserved.";
		}

		return valid;
	}

	for (size_t i = 0u; i < m_SessionLocks.size(); ++i)
	{
		if (m_SessionLocks[i])
		{
			m_Status = m_SessionLockReasons[i];
			return false;
		}
	}

	auto candidate = std::make_shared<OWNED_PREVIEW_ASSET>();
	candidate->id = "vehicle." + std::to_string(vehicleId);
	candidate->asset = assetName;
	candidate->label = vehicle->archetypeId;
	candidate->model = vehicle->modelAssetId;
	candidate->tag = L"Prototype_Component_Model_AnimationPreview_Vehicle_" + std::to_wstring(vehicleId);
	candidate->value.pId = candidate->id.c_str();
	candidate->value.pAssetName = candidate->asset.c_str();
	candidate->value.pLabel = candidate->label.c_str();
	candidate->value.pModelAssetId = candidate->model.c_str();
	candidate->value.pPrototypeTag = candidate->tag.c_str();
	candidate->value.fPreviewScale = vehicle->modelPreScale;
	candidate->value.bPlaybackOnly = true;

	if (!Select_Asset(candidate->value, requiredClip))
	{
		return false;
	}

	m_DynamicPreviewAsset = std::move(candidate);

	return true;
}

bool_t CCharacterPreviewPanel::Select_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource)
{
	if (resource.strWorldObjectId.empty())
	{
		return Select_TargetAsset(resource.strTargetAssetName, resource.strRuntimeClip.c_str());
	}

	// 판단 1. resource.fModelPreScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (resource.Is_WorldMotion() || resource.strModelAssetId.empty() ||
		resource.strTargetAssetName != "WorldObject:" + resource.strWorldObjectId ||
		CRuntimeAssetRoot::Resolve(resource.strModelAssetId).empty() || !std::isfinite(resource.fModelPreScale) ||
		resource.fModelPreScale <= 0.f)
	{
		m_Status = "Select a native animated World Object clip; Motion rows belong to Object Tool.";
		return false;
	}

	if (Matches_AnimationResource(resource))
	{
		const bool valid =
			Has_RequiredPreviewClip(CAnimationTargetService::Resolve_Model(), resource.strRuntimeClip.c_str());

		if (!valid)
		{
			m_Status = "The selected native clip is unavailable; previous target preserved.";
		}

		return valid;
	}

	for (size_t i = 0u; i < m_SessionLocks.size(); ++i)
	{
		if (m_SessionLocks[i])
		{
			m_Status = m_SessionLockReasons[i];
			return false;
		}
	}

	auto candidate = std::make_shared<OWNED_PREVIEW_ASSET>();

	// preScale의 부동소수점 비트를 key로 보존해 소수점 문자열 반올림으로 다른 배율의 prototype을 재사용하지 않는다.
	const auto scaleBits = std::bit_cast<uint32_t>(resource.fModelPreScale);
	candidate->id = resource.strTargetAssetName + ":" + resource.strModelAssetId + ":" +
					resource.strAnimationSetAssetId + ":" + std::to_string(scaleBits);
	candidate->asset = resource.strTargetAssetName;
	candidate->label = resource.CategoryPath.size() > 1u ? resource.CategoryPath[1u] : resource.strWorldObjectId;
	candidate->model = resource.strModelAssetId;
	candidate->donor = resource.strAnimationSetAssetId;
	// Prototype tag는 실행 중 cache key이며 JSON 저장 identity를 대체하지 않는다.
	candidate->tag =
		L"Prototype_Component_Model_AnimationPreview_World_" + std::to_wstring(std::hash<string>{}(candidate->id));
	candidate->value.pId = candidate->id.c_str();
	candidate->value.pAssetName = candidate->asset.c_str();
	candidate->value.pLabel = candidate->label.c_str();
	candidate->value.pModelAssetId = candidate->model.c_str();
	candidate->value.pPrototypeTag = candidate->tag.c_str();
	candidate->value.fPreviewScale = resource.fModelPreScale;
	candidate->value.fPreviewYawDegrees = 0.f;
	candidate->value.bPlaybackOnly = true;
	candidate->value.pAnimationSetAssetId = candidate->donor.empty() ? nullptr : candidate->donor.c_str();

	if (!Select_Asset(candidate->value, resource.strRuntimeClip.c_str()))
	{
		return false;
	}

	m_DynamicPreviewAsset = std::move(candidate);

	return true;
}

bool_t CCharacterPreviewPanel::Matches_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource) const
{
	// 판단 1. m_pPreviewAsset의 멤버 pModelAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (resource.Is_WorldMotion() || !m_pPreviewAsset || m_pPreviewObject.expired() ||
		m_iPreviewLevelIndex != CGameInstance::Get().Get_CurrentLevelID() ||
		resource.strTargetAssetName != m_pPreviewAsset->pAssetName ||
		resource.strTargetAssetName != CAnimationTargetService::Resolve_AssetName())
	{
		return false;
	}

	if (resource.strWorldObjectId.empty())
	{
		return true;
	}

	return resource.strModelAssetId == m_pPreviewAsset->pModelAssetId &&
		   resource.fModelPreScale == m_pPreviewAsset->fPreviewScale &&
		   resource.strAnimationSetAssetId ==
			   (m_pPreviewAsset->pAnimationSetAssetId ? m_pPreviewAsset->pAnimationSetAssetId : "");
}

// 호출 위치 · CCharacterPreviewPanel::Set_PreviewRootMotionOffset
// multiplier 값을 m_fPreviewScaleMultiplier에 기록한다. 입력 multiplier와 m_pPreviewAsset를 Resolve_KoukuPreviewBodyMultiplier에 전달한다.
bool_t CCharacterPreviewPanel::Set_PreviewScaleMultiplier(
	const shared_ptr<Engine::CModel>& expectedModel, const f32_t multiplier)
{
	// 판단 1. multiplier가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(multiplier) || multiplier <= 0.f)
	{
		m_Status = "Preview scale is unavailable from BossCatalog; previous preview scale preserved.";
		return false;
	}

	const auto body = dynamic_pointer_cast<CPart_Body>(m_pPreviewObject.lock());

	// 판단 2. body의 멤버 Update에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == body || nullptr == expectedModel || nullptr == m_pPreviewAsset ||
		body->Get_Model() != expectedModel || CAnimationTargetService::Resolve_Model() != expectedModel)
	{
		return false;
	}

	auto& root = m_PreviewParentMatrices[m_iPreviewParentMatrixIndex];

	m_fPreviewScaleMultiplier = multiplier;

	const f32_t currentMultiplier = Resolve_KoukuPreviewBodyMultiplier(m_pPreviewAsset, multiplier);

	XMStoreFloat4x4(
		&root,
		XMMatrixScaling(currentMultiplier, currentMultiplier, currentMultiplier) *
			XMLoadFloat4x4(&m_PreviewUnscaledParentMatrix));
	float3_t worldOffset;

	XMStoreFloat3(
		&worldOffset,
		XMVector3TransformNormal(XMLoadFloat3(&m_PreviewRootMotionOffset), XMLoadFloat4x4(&root)));
	root._41 += worldOffset.x;
	root._42 += worldOffset.y;
	root._43 += worldOffset.z;
	CAnimationTargetService::Bind_Preview(expectedModel, m_pPreviewAsset->pAssetName, root);
	// ImGui can seek after the level update; refresh the existing part's cached
	// combined matrix immediately without advancing its animation clock.
	body->Update(0.f);

	// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto weapon = m_pPreviewWeaponObject.lock())
	{
		weapon->Update(0.f);
	}

	Synchronize_PreviewWeapon();

	return true;
}

// modelOffset 값을 m_PreviewRootMotionOffset에 기록한다. expectedModel, m_fPreviewScaleMultiplier를 Set_PreviewScaleMultiplier에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CCharacterPreviewPanel::Set_PreviewRootMotionOffset(
	const shared_ptr<Engine::CModel>& expectedModel, const float3_t& modelOffset)
{
	const auto body = dynamic_pointer_cast<CPart_Body>(m_pPreviewObject.lock());

	// 판단 1. modelOffset.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!expectedModel || !body || body->Get_Model() != expectedModel ||
		CAnimationTargetService::Resolve_Model() != expectedModel ||
		m_iPreviewLevelIndex != CGameInstance::Get().Get_CurrentLevelID() || !std::isfinite(modelOffset.x) ||
		!std::isfinite(modelOffset.y) || !std::isfinite(modelOffset.z))
	{
		return false;
	}

	m_PreviewRootMotionOffset = modelOffset;

	return Set_PreviewScaleMultiplier(expectedModel, m_fPreviewScaleMultiplier);
}

// m_pPreviewAsset가 null인 경우 이 단계에서 반환한다.
void CCharacterPreviewPanel::Synchronize_PreviewWeapon()
{
	// 판단 1. m_pPreviewAsset의 멤버 pAssetName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pPreviewAsset)
	{
		return;
	}

	const auto body = dynamic_pointer_cast<CPart_Body>(m_pPreviewObject.lock());

	// Read live tuning on every seek/play frame, including a paused clip while
	// the designer adjusts a held weapon. The player Clown variant is excluded.
	if (nullptr != body && nullptr != body->Get_Model() &&
		nullptr != Resolve_KoukuPreviewArchetype(m_pPreviewAsset->pAssetName))
	{
		const f32_t scale = Resolve_KoukuPreviewBodyMultiplier(m_pPreviewAsset, m_fPreviewScaleMultiplier);
		auto& root = m_PreviewParentMatrices[m_iPreviewParentMatrixIndex];

		XMStoreFloat4x4(&root, XMMatrixScaling(scale, scale, scale) * XMLoadFloat4x4(&m_PreviewUnscaledParentMatrix));
		float3_t worldOffset;

		XMStoreFloat3(
			&worldOffset,
			XMVector3TransformNormal(XMLoadFloat3(&m_PreviewRootMotionOffset), XMLoadFloat4x4(&root)));
		root._41 += worldOffset.x;
		root._42 += worldOffset.y;
		root._43 += worldOffset.z;
		CAnimationTargetService::Bind_Preview(body->Get_Model(), m_pPreviewAsset->pAssetName, root);
		body->Update(0.f);
	}

	const char* archetype = Resolve_KoukuPreviewArchetype(m_pPreviewAsset->pAssetName);

	if (nullptr == archetype)
	{
		return;
	}

	const auto* boss = CActorCatalog::Find_Boss(archetype);

	if (nullptr == boss || boss->weaponModel.empty())
	{
		return;
	}

	const char* socket = CLoading_BossKoukuSaydon::Get_WeaponSocketBone();
	const auto weapon = dynamic_pointer_cast<CPart_Body>(m_pPreviewWeaponObject.lock());

	if (nullptr == body || nullptr == weapon || nullptr == body->Get_Model() || nullptr == weapon->Get_Model())
	{
		return;
	}

	const auto bodyRoot = dynamic_pointer_cast<CTransform>(body->Get_Component(g_strTransformComTag));
	const auto bodyModel = body->Get_Model();
	const auto weaponModel = weapon->Get_Model();

	if (nullptr == bodyRoot || !bodyModel->Has_Bone(socket))
	{
		return;
	}

	matrix_t weaponLocal = XMMatrixIdentity();
#ifdef _DEBUG
	if (const auto* arena = CLevel_KoukuSaydonArena::Get_Active())
	{
		if (const auto npc = arena->Debug_FindArenaBoss(archetype))
		{
			const f32_t scale = npc->Get_DebugWeaponScale();
			weaponLocal = XMLoadFloat4x4(&npc->Get_DebugWeaponRotation()) * XMMatrixScaling(scale, scale, scale);
		}
	}
#endif
	// Mirror CKoukuSaydon's tuned socket transform once; the body bone already carries
	// body pre-scale and the selected actor parent carries its live multiplier.
	XMStoreFloat4x4(
		&m_PreviewWeaponParentMatrices[m_iPreviewParentMatrixIndex],
		weaponLocal * bodyModel->Get_BoneMatrix(socket) * XMLoadFloat4x4(bodyRoot->Get_WorldMatrixPtr()) *
			XMLoadFloat4x4(&m_PreviewParentMatrices[m_iPreviewParentMatrixIndex]));
	weapon->Update(0.f);
	weapon->Set_WeaponReplacementBody(bodyModel);
	CKoukuSaydonPresentationPartsService::Synchronize_SaydonHammerPose(bodyModel, weaponModel, m_PreviewWeaponRestPose);
	float4x4_t weaponRoot;

	if (weapon->Try_Get_PresentationRootMatrix(&weaponRoot))
	{
		CAnimationTargetService::Bind_PreviewWeapon(bodyModel, weaponModel, weaponRoot);
	}
}

// body, m_pPreviewAsset->pAssetName를 EFFECT_V2_TARGET::From_PreviewBody에 넘긴다.
Client::EFFECT_V2_TARGET CCharacterPreviewPanel::Get_PreviewEffectTarget() const
{
	const auto body = dynamic_pointer_cast<CPart_Body>(m_pPreviewObject.lock());

	if (nullptr == body || nullptr == m_pPreviewAsset ||
		m_iPreviewLevelIndex != CGameInstance::Get().Get_CurrentLevelID() ||
		body->Get_Model() != CAnimationTargetService::Resolve_Model())
	{
		return {};
	}

	return EFFECT_V2_TARGET::From_PreviewBody(body, m_pPreviewAsset->pAssetName);
}

bool_t CCharacterPreviewPanel::Select_Asset(const ANIMATION_PREVIEW_ASSET& asset, const char* requiredClip)
{
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t bRaidCompositionPreview =
		(currentLevel == ETOUI(LEVEL::VALTAN_ARENA) || currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA)) &&
		nullptr != asset.pAssetName &&
		(Is_CompositionAnimationTargetAsset(asset.pAssetName) ||
		 string_view(asset.pAssetName).starts_with("Vehicle_") ||
		 string_view(asset.pAssetName).starts_with("WorldObject:"));

	if (currentLevel != ETOUI(LEVEL::CHARACTER_SELECT) && currentLevel != ETOUI(LEVEL::DEVELOPMENT) &&
		!bRaidCompositionPreview)
	{
		m_Status =
			"Character previews are admitted in Character Select or Development; raid arenas also admit the registered Composition animation bodies.";
		return false;
	}

	if (m_iPreparedGenericPreviewLevelIndex != currentLevel)
	{
		m_iPreparedGenericPreviewLevelIndex = currentLevel;
		m_PreparedGenericPreviewAssetIds.clear();
	}

	vector_t previewPosition = XMVectorSet(2.5f, 0.f, 0.f, 1.f);
	f32_t previewYawDegrees = 0.f;
	string strPlacementSource = "scene character / world-right";
	const shared_ptr<CCharacter> character = CAnimationTargetService::Resolve_SceneCharacter();

	if (bRaidCompositionPreview)
	{
		float3_t placement{};

		// 판단 1. XMConvertToRadians도 previewYawDegrees를 사용하므로 먼저 Try_ResolveRaidPreviewPlacement의 결과를 확인한다.
		// 이 경우에는 false를 반환한다.
		if (!Try_ResolveRaidPreviewPlacement(currentLevel, placement, previewYawDegrees, strPlacementSource))
		{
			m_Status = "Arena preview placement unavailable: " + strPlacementSource + ".";
			return false;
		}

		previewPosition = XMVectorSetW(XMLoadFloat3(&placement), 1.f);
	}
	else if (nullptr != character && nullptr != character->Get_Transform())
	{
		previewPosition = XMVectorAdd(previewPosition, character->Get_Transform()->Get_State(STATE::POSITION));
		previewPosition = XMVectorSetW(previewPosition, 1.f);
	}

	const size_t stagedParentMatrixIndex = (m_iPreviewParentMatrixIndex + 1u) % m_PreviewParentMatrices.size();
	float4x4_t& stagedParentMatrix = m_PreviewParentMatrices[stagedParentMatrixIndex];

	XMStoreFloat4x4(
		&stagedParentMatrix,
		(bRaidCompositionPreview ? XMMatrixRotationY(XMConvertToRadians(previewYawDegrees)) : XMMatrixIdentity()) *
			XMMatrixTranslationFromVector(previewPosition));

	shared_ptr<CGameObject> stagedObject;
	shared_ptr<CGameObject> stagedWeapon;
	shared_ptr<CCharacter> stagedCharacter;
	shared_ptr<CValtan> stagedValtan;
	shared_ptr<CPart_Body> stagedBody;
	vector<float4x4_t> stagedWeaponRestPose;

	if (asset.bPlayableClassBody)
	{
		PLAYABLE_CHARACTER_PREVIEW_COMPOSITION composition;

		// 판단 2. composition.pSpec의 멤버 eCharacterClass에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!CPlayableCharacterPreviewContract::Stage(asset, composition) || nullptr == composition.pSpec ||
			PLAYABLE_PREVIEW_OWNER_KIND::CHARACTER != composition.eOwnerKind)
		{
			m_Status = string("Playable preview composition is not admitted: ") + asset.pAssetName;
			return false;
		}

		if (!CLoading_Character::Is_Ready(currentLevel, composition.pSpec->eCharacterClass) &&
			FAILED(
				CLoading_Character::Ensure_Prototypes(
					m_pDevice,
					m_pContext,
					currentLevel,
					composition.pSpec->eCharacterClass)))
		{
			m_Status = string("Playable preview assets failed to prepare: ") + asset.pAssetName;
			return false;
		}

		CCharacter::CHARACTER_DESC desc{};
		desc.iPrototypeLevelIndex = currentLevel;
		desc.pSpec = composition.pSpec;
		desc.fSpeedPerSec = 6.f;
		desc.fRotationPerSec = 180.f;
		desc.vPosition =
			float3_t(XMVectorGetX(previewPosition), XMVectorGetY(previewPosition), XMVectorGetZ(previewPosition));
		desc.strNickName = "Model View";
		desc.isLocallyControlled = false;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					currentLevel,
					TEXT("Prototype_GameObject_Character"),
					currentLevel,
					TEXT("Layer_AnimationPreview"),
					&desc,
					&stagedObject)))
		{
			m_Status = string("Playable preview parts failed to stage: ") + asset.pAssetName;
			return false;
		}

		stagedCharacter = dynamic_pointer_cast<CCharacter>(stagedObject);

		if (nullptr == stagedCharacter || nullptr == stagedCharacter->Get_BodyModel() ||
			stagedCharacter->Get_Spec() != composition.pSpec)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				currentLevel,
				TEXT("Layer_AnimationPreview"),
				stagedObject);
			m_Status = "Playable preview did not expose its Character composition.";
			return false;
		}

		LostArk::Shared::PLAYER_STANCE_ID previewStance = composition.eFallbackStance;

		if (nullptr != character && nullptr != character->Get_Spec() &&
			character->Get_Spec()->eCharacterClass == composition.pSpec->eCharacterClass)
		{
			LostArk::Shared::PLAYER_STANCE_ID sceneStance;

			if (character->Try_Get_NetworkStance(sceneStance))
			{
				previewStance = sceneStance;
			}
		}

		stagedCharacter->Apply_NetworkStance(previewStance);
	}
	else if (nullptr != asset.pBossArchetypeId)
	{
		if (string{asset.pBossArchetypeId} != "BOSS_VALTAN")
		{
			m_Status = string("Boss preview composition is not admitted: ") + asset.pAssetName;
			return false;
		}

		const BOSS_ACTOR_ENTRY* pBoss = CActorCatalog::Find_Boss(asset.pBossArchetypeId);

		if (nullptr == pBoss || pBoss->clientPresentationId != "boss.valtan.client.v1")
		{
			m_Status =
				nullptr == pBoss ? CActorCatalog::Get_Status() : "Boss preview presentation contract is not admitted.";
			return false;
		}

		// 판단 3. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
		if (!CLoading_BossValtan::Is_Ready(currentLevel) &&
			FAILED(CLoading_BossValtan::Ensure_Prototypes(m_pDevice, m_pContext, currentLevel)))
		{
			m_Status = string("Boss preview assets failed to prepare: ") + asset.pAssetName;
			return false;
		}

		CValtan::VALTAN_DESC desc{};
		desc.iPrototypeLevelIndex = currentLevel;
		desc.vPosition =
			float3_t(XMVectorGetX(previewPosition), XMVectorGetY(previewPosition), XMVectorGetZ(previewPosition));
		desc.fScale = pBoss->presentationScale;
		desc.fCollisionRadius = 0.f;
		desc.isServerAuthoritative = false;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					currentLevel,
					TEXT("Prototype_GameObject_Valtan"),
					currentLevel,
					TEXT("Layer_AnimationPreview"),
					&desc,
					&stagedObject)))
		{
			m_Status = "Valtan product composition failed to stage.";
			return false;
		}

		stagedValtan = dynamic_pointer_cast<CValtan>(stagedObject);
		float4x4_t presentationRoot{};

		if (nullptr == stagedValtan || nullptr == stagedValtan->Get_BodyModel() ||
			!stagedValtan->Try_Get_PresentationRootMatrix(&presentationRoot))
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				currentLevel,
				TEXT("Layer_AnimationPreview"),
				stagedObject);
			m_Status = "Valtan preview did not expose its body/weapon presentation root.";
			return false;
		}
	}
	else
	{
		if ((currentLevel == ETOUI(LEVEL::CHARACTER_SELECT) || currentLevel == ETOUI(LEVEL::DEVELOPMENT) ||
			 bRaidCompositionPreview) &&
			!m_PreparedGenericPreviewAssetIds.contains(asset.pId))
		{
			const std::filesystem::path modelPath = CRuntimeAssetRoot::Resolve(asset.pModelAssetId);
			const matrix_t previewTransform =
				XMMatrixScaling(asset.fPreviewScale, asset.fPreviewScale, asset.fPreviewScale) *
				XMMatrixRotationY(XMConvertToRadians(asset.fPreviewYawDegrees));
			unique_ptr<CModel> model;

			if (!modelPath.empty() && std::filesystem::is_regular_file(modelPath))
			{
				MODEL_ASSET_LOAD_DESC description;

				if (!CActorCatalog::Build_ModelLoadDescription(asset.pModelAssetId, description, m_Status))
				{
					return false;
				}

				model = CModel::Create(m_pDevice, m_pContext, MODEL::ANIM, description, previewTransform);
			}

			// 판단 4. model의 멤버 Attach_AnimationSet에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (nullptr == model)
			{
				m_Status = string("Preview asset failed to prepare: ") + asset.pModelAssetId;
				return false;
			}

			/* Merged before the prototype is published so the clip table this
			   level hands to the tools is complete on its first read. */
			if (nullptr != asset.pAnimationSetAssetId)
			{
				const std::filesystem::path donorPath = CRuntimeAssetRoot::Resolve(asset.pAnimationSetAssetId);
				unique_ptr<CModel> donor;

				if (!donorPath.empty() && std::filesystem::is_regular_file(donorPath))
				{
					donor = CModel::Create(
						m_pDevice,
						m_pContext,
						MODEL::ANIM,
						donorPath.string().c_str(),
						previewTransform);
				}

				if (nullptr == donor || FAILED(model->Attach_AnimationSet(*donor)))
				{
					m_Status = string("Preview animation set is not admitted: ") + asset.pAnimationSetAssetId;
					return false;
				}
			}

			if (FAILED(CGameInstance::Get().Add_Prototype(currentLevel, asset.pPrototypeTag, std::move(model))))
			{
				m_Status = string("Preview asset failed to prepare: ") + asset.pModelAssetId;
				return false;
			}

			/* The weapon is a static mesh riding one bone, so it takes no
			   animation and no preview yaw of its own: the socket bone matrix
			   already carries both. Only the unit ratio between the two
			   authored assets belongs here. */
			if (Declares_Weapon(asset))
			{
				const std::filesystem::path weaponPath = CRuntimeAssetRoot::Resolve(asset.pWeaponModelAssetId);
				unique_ptr<CModel> weaponModel;

				if (!weaponPath.empty() && std::filesystem::is_regular_file(weaponPath) &&
					std::isfinite(asset.fWeaponScale) && asset.fWeaponScale > 0.f)
				{
					MODEL_ASSET_LOAD_DESC description;

					if (!CActorCatalog::Build_ModelLoadDescription(asset.pWeaponModelAssetId, description, m_Status))
					{
						return false;
					}

					weaponModel = CModel::Create(
						m_pDevice,
						m_pContext,
						MODEL::NONANIM,
						description,
						XMMatrixScaling(asset.fWeaponScale, asset.fWeaponScale, asset.fWeaponScale));
				}

				if (nullptr == weaponModel ||
					FAILED(
						CGameInstance::Get()
							.Add_Prototype(currentLevel, asset.pWeaponPrototypeTag, std::move(weaponModel))))
				{
					m_Status = string("Preview weapon failed to prepare: ") + asset.pWeaponModelAssetId;
					return false;
				}
			}

			m_PreparedGenericPreviewAssetIds.insert(asset.pId);
		}

		CPart_Body::PART_BODY_DESC desc{};
		desc.pParentMatrix = &stagedParentMatrix;
		desc.iPrototypeLevelIndex = currentLevel;
		desc.strModelTag = asset.pPrototypeTag;
		desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
		// 원본 참고·변신 몸체도 descriptor의 렌더 정책을 사용하며 보스 장비 조회와 분리한다.
		desc.bUseActorRenderPolicy = asset.bUseActorRenderPolicy;
		desc.pInitialAnimation = nullptr;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					currentLevel,
					TEXT("Prototype_GameObject_Part_Body"),
					currentLevel,
					TEXT("Layer_AnimationPreview"),
					&desc,
					&stagedObject)))
		{
			m_Status = string("Preview asset is not admitted: ") + asset.pModelAssetId;
			return false;
		}

		stagedBody = dynamic_pointer_cast<CPart_Body>(stagedObject);

		if (nullptr == stagedBody || nullptr == stagedBody->Get_Model())
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				currentLevel,
				TEXT("Layer_AnimationPreview"),
				stagedObject);
			m_Status = "Preview body did not expose an animated CModel.";
			return false;
		}

		const char* previewArchetype = Resolve_KoukuPreviewArchetype(asset.pAssetName);
		const BOSS_ACTOR_ENTRY* previewBoss =
			nullptr == previewArchetype ? nullptr : CActorCatalog::Find_Boss(previewArchetype);

		if (nullptr != previewArchetype && nullptr == previewBoss)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				currentLevel,
				TEXT("Layer_AnimationPreview"),
				stagedObject);
			m_Status = "KoukuSaydon preview catalog is unavailable: " + CActorCatalog::Get_Status();
			return false;
		}

		if (nullptr != previewBoss && !previewBoss->weaponModel.empty())
		{
			const auto rejectWeapon = [&](const string& reason)
			{
				if (nullptr != stagedWeapon)
				{
					CGameInstance::Get().Remove_GameObject_from_Layer(
						currentLevel,
						TEXT("Layer_AnimationPreview"),
						stagedWeapon);
				}

				CGameInstance::Get().Remove_GameObject_from_Layer(
					currentLevel,
					TEXT("Layer_AnimationPreview"),
					stagedObject);
				m_Status = "Saydon weapon preview could not stage: " + reason;
				return false;
			};

			const char* socket = CLoading_BossKoukuSaydon::Get_WeaponSocketBone();
			const string weaponCacheId = string(previewArchetype) + "_Weapon";
			const wstring_t weaponPrototype = L"Prototype_Component_Model_AnimationPreview_KoukuSaydon_" +
											  wstring_t(weaponCacheId.begin(), weaponCacheId.end());

			if (!stagedBody->Get_Model()->Has_Bone(socket))
			{
				return rejectWeapon("right-hand bone b_wp_1 is missing");
			}

			if (!m_PreparedGenericPreviewAssetIds.contains(weaponCacheId))
			{
				/* Use the same catalog material and pre-transform as CKoukuSaydon. Both
				Saydon's staff and the large Saydon hammer are animated models. */
				const f32_t weaponScale = previewBoss->weaponModelPreScale;
				const float3_t weaponRotation = previewBoss->weaponModelPreRotationDegrees;

				if (!std::isfinite(weaponScale) || weaponScale <= 0.f || !std::isfinite(weaponRotation.x) ||
					!std::isfinite(weaponRotation.y) || !std::isfinite(weaponRotation.z))
				{
					return rejectWeapon("BossCatalog weapon transform is invalid");
				}

				MODEL_ASSET_LOAD_DESC weaponLoad;
				string materialStatus;

				if (!CActorCatalog::Build_ModelLoadDescription(previewBoss->weaponModel, weaponLoad, materialStatus))
				{
					return rejectWeapon("weapon material input failed: " + materialStatus);
				}

				unique_ptr<CModel> model = CModel::Create(
					m_pDevice,
					m_pContext,
					MODEL::ANIM,
					weaponLoad,
					XMMatrixRotationRollPitchYaw(
						XMConvertToRadians(weaponRotation.x),
						XMConvertToRadians(weaponRotation.y),
						XMConvertToRadians(weaponRotation.z)) *
						XMMatrixScaling(weaponScale, weaponScale, weaponScale));

				if (nullptr == model ||
					FAILED(CGameInstance::Get().Add_Prototype(currentLevel, weaponPrototype, std::move(model))))
				{
					return rejectWeapon(previewBoss->weaponModel);
				}

				m_PreparedGenericPreviewAssetIds.insert(weaponCacheId);
			}

			stagedBody->Update(0.f);
			XMStoreFloat4x4(
				&m_PreviewWeaponParentMatrices[stagedParentMatrixIndex],
				stagedBody->Get_Model()->Get_BoneMatrix(socket) * XMLoadFloat4x4(&stagedParentMatrix));
			CPart_Body::PART_BODY_DESC weaponDesc{};
			weaponDesc.pParentMatrix = &m_PreviewWeaponParentMatrices[stagedParentMatrixIndex];
			weaponDesc.iPrototypeLevelIndex = currentLevel;
			weaponDesc.strModelTag = weaponPrototype;
			weaponDesc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
			weaponDesc.bUseActorRenderPolicy = true;

			if (FAILED(
					CGameInstance::Get().Add_GameObject_to_Layer(
						currentLevel,
						TEXT("Prototype_GameObject_Part_Body"),
						currentLevel,
						TEXT("Layer_AnimationPreview"),
						&weaponDesc,
						&stagedWeapon)))
			{
				return rejectWeapon("animated weapon part creation failed");
			}

			const auto weapon = dynamic_pointer_cast<CPart_Body>(stagedWeapon);

			if (nullptr == weapon || nullptr == weapon->Get_Model())
			{
				return rejectWeapon("weapon model is unavailable");
			}

			const auto weaponModel = weapon->Get_Model();
			weaponModel->Set_AnimPaused(true);
			matrix_t local;

			for (uint32_t i = 0u; weaponModel->Get_BoneRestLocalMatrix(i, local); ++i)
			{
				float4x4_t stored;

				XMStoreFloat4x4(&stored, local);
				stagedWeaponRestPose.push_back(stored);
			}

			if (stagedWeaponRestPose.empty())
			{
				return rejectWeapon("weapon skeleton rest pose is unavailable");
			}
		}
		else if (Declares_Weapon(asset))
		{
			const shared_ptr<CTransform> bodyRoot =
				dynamic_pointer_cast<CTransform>(stagedBody->Get_Component(g_strTransformComTag));

			if (nullptr == bodyRoot)
			{
				CGameInstance::Get().Remove_GameObject_from_Layer(
					currentLevel,
					TEXT("Layer_AnimationPreview"),
					stagedObject);
				m_Status = "Preview body did not expose its visual root.";
				return false;
			}

			CPart_Equipment::PART_EQUIPMENT_DESC weaponDesc{};
			weaponDesc.pParentMatrix = &stagedParentMatrix;
			weaponDesc.iPrototypeLevelIndex = currentLevel;
			weaponDesc.strModelTag = asset.pWeaponPrototypeTag;
			weaponDesc.strShaderTag = TEXT("Prototype_Component_Shader_VtxMeshBinary");
			weaponDesc.pSkeletonModel = stagedBody->Get_Model();
			weaponDesc.pSocketBoneName = asset.pWeaponSocketBone;
			weaponDesc.pSocketRootMatrix = bodyRoot->Get_WorldMatrixPtr();

			if (nullptr != asset.pWeaponMaterialProfileId)
			{
				weaponDesc.strMaterialProfileId = asset.pWeaponMaterialProfileId;
			}

			/* A missing socket bone is reported by CPart_Equipment rather than
			   guessed at, so a rig without the hand bone loses the whole
			   selection instead of previewing a weapon stuck at the origin. */
			if (FAILED(
					CGameInstance::Get().Add_GameObject_to_Layer(
						currentLevel,
						TEXT("Prototype_GameObject_Part_Equipment"),
						currentLevel,
						TEXT("Layer_AnimationPreview"),
						&weaponDesc,
						&stagedWeapon)))
			{
				CGameInstance::Get().Remove_GameObject_from_Layer(
					currentLevel,
					TEXT("Layer_AnimationPreview"),
					stagedObject);
				m_Status = string("Preview weapon is not admitted on ") + asset.pWeaponSocketBone + ": " +
						   asset.pWeaponModelAssetId;
				return false;
			}
		}
	}

	const auto authoredModel = stagedCharacter ? stagedCharacter->Get_BodyModel()
							   : stagedValtan  ? stagedValtan->Get_BodyModel()
							   : stagedBody    ? stagedBody->Get_Model()
											   : nullptr;

	if (authoredModel && !string_view(asset.pAssetName).starts_with("WorldObject:"))
	{
		string authoredStatus;

		if (!CBoneAnimationDocument::Load_IntoModel(*authoredModel, asset.pAssetName, authoredStatus))
		{
			OutputDebugStringA(("[AuthoredAnimation] " + authoredStatus + "\n").c_str());
		}
	}

	// 판단 5. 설치 catalog를 읽은 뒤 파일이 바뀌어도 실제 Clone의 clip을 확인한 다음에만 기존 target을 교체한다.
	if (!Has_RequiredPreviewClip(authoredModel, requiredClip))
	{
		if (stagedWeapon)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				currentLevel,
				TEXT("Layer_AnimationPreview"),
				stagedWeapon);
		}

		CGameInstance::Get().Remove_GameObject_from_Layer(currentLevel, TEXT("Layer_AnimationPreview"), stagedObject);
		m_Status = "The staged model does not expose the requested clip; previous preview preserved.";
		return false;
	}

	/* The new body is staged before the old one is dropped, so a failure above
	   leaves the previous target published and editable. */
	Release(true);
	m_iPreviewParentMatrixIndex = stagedParentMatrixIndex;
	m_PreviewUnscaledParentMatrix = stagedParentMatrix;
	m_pPreviewObject = stagedObject;
	/* Published after Release so the drop of the previous selection cannot take
	   the weapon that was just staged for this one. */
	m_pPreviewWeaponObject = stagedWeapon;
	m_PreviewWeaponRestPose = std::move(stagedWeaponRestPose);
	m_pPreviewAsset = &asset;
	m_iPreviewLevelIndex = currentLevel;

	if (nullptr != stagedCharacter)
	{
		CAnimationTargetService::Bind_Preview(stagedCharacter);
		m_Status = string("Previewing live Character parts for ") + asset.pLabel +
				   " 2.5 m to the right of the scene character.";
	}
	else if (nullptr != stagedValtan)
	{
		CAnimationTargetService::Bind_Preview(stagedValtan, asset.pAssetName);
		m_Status = string("Target=ARENA CLONE | ") + asset.pLabel + " body+axe | anchor=" + strPlacementSource +
				   " | collision=OFF | Server Valtan=UNCHANGED.";
	}
	else
	{
		CAnimationTargetService::Bind_Preview(stagedBody->Get_Model(), asset.pAssetName, stagedParentMatrix);
		CAnimationTargetService::Bind_PreviewAfterimageParts(
			stagedBody,
			dynamic_pointer_cast<CPart_Body>(stagedWeapon));
		m_Status = bRaidCompositionPreview
					   ? string("Target=LOCAL ARENA REFERENCE | ") + asset.pLabel + " | anchor=" + strPlacementSource +
							 " | collision=OFF | Server boss=UNCHANGED."
					   : string("Previewing ") + asset.pLabel +
							 (nullptr != stagedWeapon ? " and its socketed weapon" : "") +
							 " 2.5 m to the right of the scene character.";
	}

	Synchronize_PreviewWeapon();

	return true;
}

// asset.pWeaponModelAssetId가 유효한 경우 그리고 asset.pWeaponPrototypeTag가 유효한 경우 그리고 asset.pWeaponSocketBone가 유효한 경우 true를 반환한다.
bool_t CCharacterPreviewPanel::Declares_Weapon(const ANIMATION_PREVIEW_ASSET& asset)
{
	return nullptr != asset.pWeaponModelAssetId && nullptr != asset.pWeaponPrototypeTag &&
		   nullptr != asset.pWeaponSocketBone;
}

CCharacterPreviewPanel::~CCharacterPreviewPanel()
{
	/* The owning tool may outlive the level the body was staged into, so the
	   layer removal is skipped and only the published target is cleared. */
	Release(false);
}

// 호출 위치 · CCharacterPreviewPanel::On_LevelChanged
// m_PreviewWeaponRestPose에 보관한 항목을 비운다.
void CCharacterPreviewPanel::Release(const bool_t removeFromLayer)
{
	// 판단 1. m_pPreviewWeaponObject, m_pPreviewObject의 참조를 해제한다.
	m_PreviewRootMotionOffset = {};
	m_fPreviewScaleMultiplier = 1.f;

	const shared_ptr<CGameObject> previewObject = m_pPreviewObject.lock();
	const shared_ptr<CGameObject> previewWeapon = m_pPreviewWeaponObject.lock();

	/* The weapon rides the body's bone, so it is dropped whenever the body is,
	   including the early return where the body already expired on its own. */
	if (nullptr != previewWeapon && removeFromLayer &&
		m_iPreviewLevelIndex == CGameInstance::Get().Get_CurrentLevelID())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(
			m_iPreviewLevelIndex,
			TEXT("Layer_AnimationPreview"),
			previewWeapon);
	}

	m_pPreviewWeaponObject.reset();
	m_PreviewWeaponRestPose.clear();

	if (nullptr == previewObject)
	{
		if (nullptr != m_pPreviewAsset || UINT32_MAX != m_iPreviewLevelIndex)
		{
			CAnimationTargetService::Clear_Preview();
		}

		m_pPreviewObject.reset();
		m_pPreviewAsset = nullptr;
		m_iPreviewLevelIndex = UINT32_MAX;
		return;
	}

	CAnimationTargetService::Clear_Preview();

	if (removeFromLayer && m_iPreviewLevelIndex == CGameInstance::Get().Get_CurrentLevelID())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(
			m_iPreviewLevelIndex,
			TEXT("Layer_AnimationPreview"),
			previewObject);
	}

	m_pPreviewObject.reset();
	m_pPreviewAsset = nullptr;
	m_iPreviewLevelIndex = UINT32_MAX;
}
NS_END
