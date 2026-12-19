#include "Loader.h"
#include "Client_StdDefines.h"
#include "Loading_CharacterPrototype.h"
#ifdef _DEBUG
#include "ActorCatalog.h"
#include "AnimationPreviewAssets.h"
#include "GameInstance.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"
#include <cmath>

#endif
#include "CharacterCatalog.h"
#include "Loading_Character.h"

NS_BEGIN(Client)

using LostArk::Shared::Is_Supported_Playable_Character_Class;

// 디버그에서는 승인 직업 하나를, 제품에서는 선택 가능한 전체 직업을 미리 준비한다.
HRESULT CLoader::Ready_CharacterSelectClasses(uint32_t level)
{
#ifdef _DEBUG
	return Ready_PlayableCharacter(level);
#else
	return Ready_PlayableCharacters(level, CCharacterCatalog::CHARACTER_SELECT_CLASSES);
#endif
}

// 서버가 승인한 한 직업을 같은 모델 준비 경로에 넘긴다.
HRESULT CLoader::Ready_PlayableCharacter(uint32_t level)
{
	return Ready_PlayableCharacters(level, {&m_ePreparedCharacterClass, 1u});
}

// 직업 목록을 검증한 뒤 공용 원형과 직업별 모델을 준비한다.
// Initialize에서 확정한 입력을 사용하며 모델별 완료 수를 로딩 화면에 전달한다.
HRESULT CLoader::Ready_PlayableCharacters(uint32_t iLevelIndex, span<const CHARACTER_CLASS_ID> characterClasses)
{
	if (iLevelIndex >= ETOUI(LEVEL::END) || characterClasses.empty())
	{
		return E_INVALIDARG;
	}

	for (const auto characterClass : characterClasses)
	{
		if (!Is_Supported_Playable_Character_Class(characterClass))
		{
			return E_INVALIDARG;
		}
	}

	CLoading_Character::Begin_LevelLoad(iLevelIndex);

	if (FAILED(Ready_AnimatedMeshShader(iLevelIndex)) || FAILED(Ready_Character_Shared_Prototypes(iLevelIndex)))
	{
		return E_FAIL;
	}

	for (size_t classIndex = 0; classIndex < characterClasses.size(); ++classIndex)
	{
		const auto characterClass = characterClasses[classIndex];
		const auto authoring = m_CharacterAuthoringInputs.find(characterClass);

		// 판단 1. m_CharacterAuthoringInputs의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (authoring == m_CharacterAuthoringInputs.end() || !authoring->second)
		{
			return E_INVALIDARG;
		}

		// asset 준비가 구분한 취소와 메모리 실패를 상위 worker가 그대로 판정하도록 전달한다.
		Set_CharacterProgressTitle(classIndex, characterClasses.size(), characterClass);

		const HRESULT prepareResult = CLoading_Character::Ensure_Prototypes(
			m_pDevice,
			m_pContext,
			iLevelIndex,
			characterClass,
			&m_isCancellationRequested,
			this,
			authoring->second,
			&m_ModelBatch);

		if (FAILED(prepareResult))
		{
			return prepareResult;
		}
	}

	return S_OK;
}

// Debug 저작 미리보기의 선택적 비플레이 모델과 donor·무기를 준비한다. Release에서는 준비 없이 성공한다.
// 누락 모델 일부는 건너뛰지만 잘못된 선언·donor 불일치·등록 실패는 상위 rollback으로 전달한다.
// 호출 위치 · CLoader::Ready_For_Development
HRESULT CLoader::Ready_AnimationPreviewModels(const uint32_t iLevelIndex)
{
#ifdef _DEBUG
	if (iLevelIndex != ETOUI(LEVEL::CHARACTER_SELECT) && iLevelIndex != ETOUI(LEVEL::DEVELOPMENT))
	{
		return E_INVALIDARG;
	}

	for (const ANIMATION_PREVIEW_ASSET& asset : ANIMATION_PREVIEW_ASSETS)
	{
		if (nullptr == asset.pPrototypeTag)
		{
			return E_FAIL;
		}

		bool_t bPlayablePrototype = false;

		for (const auto characterClass : CCharacterCatalog::CHARACTER_SELECT_CLASSES)
		{
			const auto* pTags = CHARACTER_PROTOTYPE_TAGS::Find(characterClass);

			if (pTags && wstring_view(asset.pPrototypeTag) == pTags->pBody)
			{
				bPlayablePrototype = true;
				break;
			}
		}

		// 판단 1. 플레이 가능한 직업은 Character Select의 전용 준비 경로를 사용한다.
		// 이 직접 로드는 플레이 불가 배우의 선택적 저작 미리보기만 담당한다.
		if (bPlayablePrototype)
		{
			continue;
		}

		// 판단 2. asset.fPreviewScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (nullptr == asset.pModelAssetId || !std::isfinite(asset.fPreviewScale) || asset.fPreviewScale <= 0.f ||
			!std::isfinite(asset.fPreviewYawDegrees))
		{
			return E_FAIL;
		}

		// 판단 3. nullptr와 asset.pBossArchetypeId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (nullptr != asset.pBossArchetypeId)
		{
			const auto* pBoss = CActorCatalog::Find_Boss(asset.pBossArchetypeId);

			if (nullptr == pBoss || pBoss->bodyModel != asset.pModelAssetId)
			{
				return E_FAIL;
			}

			// 제품 발탄은 Model View의 선택적 콘텐츠다.
			// Character Select 진입마다 준비하지 않고 선택 또는 실제 Server spawn 전에 전용 경로로 준비한다.
			continue;
		}

		const filesystem::path path = CRuntimeAssetRoot::Resolve(asset.pModelAssetId);

		if (path.empty() || !filesystem::is_regular_file(path))
		{
			continue;
		}

		const matrix_t previewTransform =
			XMMatrixScaling(asset.fPreviewScale, asset.fPreviewScale, asset.fPreviewScale) *
			XMMatrixRotationY(XMConvertToRadians(asset.fPreviewYawDegrees));

		unique_ptr<CModel> model =
			CModel::Create(m_pDevice, m_pContext, MODEL::ANIM, path.string().c_str(), previewTransform);

		// 판단 4. model의 멤버 Attach_AnimationSet에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == model)
		{
			continue;
		}

		// 미리보기 몸체도 자기 animation donor를 선언할 수 있다.
		// 제품 보스와 같은 Attach_AnimationSet 계약으로 다른 rig donor를 거부해 잘못된 골격 표시를 막는다.
		if (nullptr != asset.pAnimationSetAssetId)
		{
			const filesystem::path donorPath = CRuntimeAssetRoot::Resolve(asset.pAnimationSetAssetId);

			if (donorPath.empty() || !filesystem::is_regular_file(donorPath))
			{
				return E_FAIL;
			}

			const unique_ptr<CModel> donor =
				CModel::Create(m_pDevice, m_pContext, MODEL::ANIM, donorPath.string().c_str(), previewTransform);

			if (nullptr == donor || FAILED(model->Attach_AnimationSet(*donor)))
			{
				return E_FAIL;
			}
		}

		if (FAILED(CGameInstance::Get().Add_Prototype(iLevelIndex, asset.pPrototypeTag, move(model))))
		{
			return E_FAIL;
		}

		// 선택적 본 부착 무기는 몸체와 함께 준비해 Development와 Character Select에서 같은 구성을 사용한다.
		// 본 행렬이 미리보기 scale·yaw를 이미 가지므로 정적 무기에는 몸체에 대한 단위 배율만 적용한다.
		const bool_t bDeclaresWeapon = nullptr != asset.pWeaponModelAssetId && nullptr != asset.pWeaponPrototypeTag &&
									   nullptr != asset.pWeaponSocketBone;

		if (!bDeclaresWeapon)
		{
			continue;
		}

		if (!std::isfinite(asset.fWeaponScale) || asset.fWeaponScale <= 0.f)
		{
			return E_FAIL;
		}

		const filesystem::path weaponPath = CRuntimeAssetRoot::Resolve(asset.pWeaponModelAssetId);

		if (weaponPath.empty() || !filesystem::is_regular_file(weaponPath))
		{
			continue;
		}

		unique_ptr<CModel> weaponModel = CModel::Create(
			m_pDevice,
			m_pContext,
			MODEL::NONANIM,
			weaponPath.string().c_str(),
			XMMatrixScaling(asset.fWeaponScale, asset.fWeaponScale, asset.fWeaponScale));

		if (nullptr == weaponModel ||
			FAILED(CGameInstance::Get().Add_Prototype(iLevelIndex, asset.pWeaponPrototypeTag, move(weaponModel))))
		{
			return E_FAIL;
		}
	}
#endif
	return S_OK;
}

NS_END
