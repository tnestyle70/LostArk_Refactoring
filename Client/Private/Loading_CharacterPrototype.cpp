#include "Loading_CharacterPrototype.h"
#include "Client_StdDefines.h"
#include "Loader.h"
#include "ActorCatalog.h"
#include "Loading.h"
#include "Prototype.h"
#include "Profiler.h"
#include "GameInstance.h"
#include "Character.h"
#include "Collider.h"
#include "Part_Body.h"
#include "Part_Equipment.h"
#include "Part_Vehicle.h"
#include "SquareHoleInstrumentCatalog.h"
#include "RuntimeAssetRoot.h"
#include "Model.h"
#include "BinaryAsset/ModelAssetData.h"
#include "EffectFailureDiagnostic.h"
#include "Loading_CharacterBoneAnimation.h"

NS_BEGIN(Client)

const CHARACTER_PROTOTYPE_TAGS* CHARACTER_PROTOTYPE_TAGS::Find(const CHARACTER_CLASS_ID characterClass)
{
	static constexpr CHARACTER_PROTOTYPE_TAGS LANCE_MASTER{
		TEXT("Prototype_Component_Model_LanceMaster"),
		{TEXT("Prototype_Component_Model_LanceMaster_Upper"),
		 TEXT("Prototype_Component_Model_LanceMaster_Lower"),
		 TEXT("Prototype_Component_Model_LanceMaster_Arm"),
		 TEXT("Prototype_Component_Model_LanceMaster_Shoulder"),
		 TEXT("Prototype_Component_Model_LanceMaster_Helmet"),
		 TEXT("Prototype_Component_Model_LanceMaster_Hair")},
		6u,
		{TEXT("Prototype_Component_Model_LanceMaster_Weapon"),
		 TEXT("Prototype_Component_Model_LanceMaster_Weapon_Short")},
		2u};

	static constexpr CHARACTER_PROTOTYPE_TAGS GUNSLINGER{
		TEXT("Prototype_Component_Model_GunSlinger"),
		{TEXT("Prototype_Component_Model_GunSlinger_Upper"),
		 TEXT("Prototype_Component_Model_GunSlinger_Lower"),
		 TEXT("Prototype_Component_Model_GunSlinger_Arm"),
		 TEXT("Prototype_Component_Model_GunSlinger_Shoulder"),
		 TEXT("Prototype_Component_Model_GunSlinger_Helmet")},
		5u,
		{TEXT("Prototype_Component_Model_GunSlinger_Weapon")},
		1u};

	static constexpr CHARACTER_PROTOTYPE_TAGS SLAYER{
		TEXT("Prototype_Component_Model_Slayer"),
		{TEXT("Prototype_Component_Model_Slayer_Upper"),
		 TEXT("Prototype_Component_Model_Slayer_Lower"),
		 TEXT("Prototype_Component_Model_Slayer_Arm"),
		 TEXT("Prototype_Component_Model_Slayer_Shoulder"),
		 TEXT("Prototype_Component_Model_Slayer_Helmet")},
		5u,
		{TEXT("Prototype_Component_Model_Slayer_Weapon")},
		1u};

	static constexpr CHARACTER_PROTOTYPE_TAGS ARTIST{
		TEXT("Prototype_Component_Model_Artist"),
		{TEXT("Prototype_Component_Model_Artist_Upper"),
		 TEXT("Prototype_Component_Model_Artist_Lower"),
		 TEXT("Prototype_Component_Model_Artist_Arm"),
		 TEXT("Prototype_Component_Model_Artist_Shoulder"),
		 TEXT("Prototype_Component_Model_Artist_Helmet"),
		 TEXT("Prototype_Component_Model_Artist_Hair")},
		6u,
		{TEXT("Prototype_Component_Model_Artist_Weapon")},
		1u};

	static constexpr CHARACTER_PROTOTYPE_TAGS DIMENSIONMASTER{
		TEXT("Prototype_Component_Model_DimensionMaster"),
		{TEXT("Prototype_Component_Model_DimensionMaster_Hair")},
		1u,
		{TEXT("Prototype_Component_Model_DimensionMaster_Weapon_L"),
		 TEXT("Prototype_Component_Model_DimensionMaster_Weapon_S"),
		 TEXT("Prototype_Component_Model_DimensionMaster_Weapon_P"),
		 TEXT("Prototype_Component_Model_DimensionMaster_Weapon_E")},
		4u};

	static constexpr CHARACTER_PROTOTYPE_TAGS WARLORD{
		TEXT("Prototype_Component_Model_Warlord"),
		{TEXT("Prototype_Component_Model_Warlord_Upper"),
		 TEXT("Prototype_Component_Model_Warlord_Lower"),
		 TEXT("Prototype_Component_Model_Warlord_Arm"),
		 TEXT("Prototype_Component_Model_Warlord_Shoulder"),
		 TEXT("Prototype_Component_Model_Warlord_Helmet"),
		 TEXT("Prototype_Component_Model_Warlord_Hair")},
		6u,
		{TEXT("Prototype_Component_Model_Warlord_Weapon"), TEXT("Prototype_Component_Model_Warlord_Shield")},
		2u};

	static constexpr CHARACTER_PROTOTYPE_TAGS GUARDIANKNIGHT{
		TEXT("Prototype_Component_Model_GuardianKnight"),
		{TEXT("Prototype_Component_Model_GuardianKnight_Upper"),
		 TEXT("Prototype_Component_Model_GuardianKnight_Lower"),
		 TEXT("Prototype_Component_Model_GuardianKnight_Arm"),
		 TEXT("Prototype_Component_Model_GuardianKnight_Shoulder"),
		 TEXT("Prototype_Component_Model_GuardianKnight_Helmet"),
		 TEXT("Prototype_Component_Model_GuardianKnight_Wing")},
		6u,
		{TEXT("Prototype_Component_Model_GuardianKnight_Weapon")},
		1u};

	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return &LANCE_MASTER;
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return &GUNSLINGER;
	case CHARACTER_CLASS_ID::SLAYER:
		return &SLAYER;
	case CHARACTER_CLASS_ID::ARTIST:
		return &ARTIST;
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return &DIMENSIONMASTER;
	case CHARACTER_CLASS_ID::WARLORD:
		return &WARLORD;
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return &GUARDIANKNIGHT;
	default:
		return nullptr;
	}
}

// 몸체·장비·탈것 파트와 캐릭터 객체, 플레이어·월드 collider 원형을 등록한다. 직업별 모델 자료는 포함하지 않는다.
// 로비와 Ready_PlayableCharacters가 각 레벨의 공용 원형을 먼저 등록한다.
HRESULT CLoader::Ready_Character_Shared_Prototypes(const uint32_t iLevelIndex)
{
	// 판단 1. Prototype_GameObject_Part_Equipment은 이후 Clone이 찾는 등록 키다. 등록 실패를 준비 단계에서 반환한다.
	// 판단 1-1. 몸체·탑승 파츠와 캐릭터, 플레이어/월드 엔티티용 충돌 원형을 같은 레벨에 차례로 등록한다.
	// 앞 원형 등록이 실패하면 다음 타입을 만들지 않고 로딩을 중단한다.
	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_GameObject_Part_Equipment"),
				CPart_Equipment::Create(m_pDevice, m_pContext))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_GameObject_Part_Body"),
				CPart_Body::Create(m_pDevice, m_pContext))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_GameObject_Part_Vehicle"),
				CPart_Vehicle::Create(m_pDevice, m_pContext))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_GameObject_Character"),
				CCharacter::Create(m_pDevice, m_pContext))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_Component_Collider_Player"),
				CCollider::Create(m_pDevice, m_pContext, COLLIDER::OBB))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_Component_Collider_WorldEntity"),
				CCollider::Create(m_pDevice, m_pContext, COLLIDER::SPHERE))))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 대표 호출 위치 · CLoading_Character::Prepare_Models
// 공유 취소 플래그가 있을 때 acquire 순서로 읽어 캐릭터 에셋 작업의 중단 요청을 확인한다. 플래그가 없으면 계속 진행한다.
static bool_t Is_Cancelled(const atomic_bool* pCancellationRequested)
{
	return nullptr != pCancellationRequested && pCancellationRequested->load(std::memory_order_acquire);
}

// 하나의 원형 또는 몸체에 합칠 애니메이션 세트를 준비할 때만 사용하는 입력이다.
struct CHARACTER_MODEL_TASK final
{
	wstring Tag;
	string AssetId;
	MODEL Type = MODEL::NONANIM;
	MODEL_ASSET_LOAD_DESC Description;
	float4x4_t Transform{};
	bool AnimationSet = false;
	bool Optional = false;
};

// 카탈로그와 경로는 작업을 나누기 전에 확정한다. 워커는 미리 배정받은 결과 칸에만 쓴다.
static bool Capture_CharacterModel(
	vector<CHARACTER_MODEL_TASK>& tasks,
	const CHARACTER_ACTOR_ENTRY* pActor,
	const atomic_bool* pCancellationRequested,
	const tchar_t* tag,
	const string& assetId,
	MODEL type,
	const matrix_t& transform,
	bool animationSet = false)
{
	if (Is_Cancelled(pCancellationRequested))
	{
		return false;
	}

	CHARACTER_MODEL_TASK task;
	task.AssetId = assetId;
	task.Type = type;
	task.AnimationSet = animationSet;
	XMStoreFloat4x4(&task.Transform, transform);

	if (animationSet)
	{
		// 애니메이션 세트는 몸체와 장비의 재질 설정을 물려받지 않는다.
		task.Description.meshPath = CRuntimeAssetRoot::Resolve(assetId);

		// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (task.Description.meshPath.empty())
		{
			return false;
		}
	}
	else
	{
		if (!tag)
		{
			return false;
		}

		task.Tag = tag;
		string status;

		if (!CActorCatalog::Build_ModelLoadDescription(assetId, task.Description, status, pActor->assetId))
		{
			OutputDebugStringA(("[Loading][Character] " + status + "\n").c_str());
			return false;
		}
	}

	tasks.push_back(std::move(task));

	return true;
}

// Run이 모든 작업을 회수할 때까지 Prepare_Models의 입력과 결과를 빌린다.
// 모델별 결과는 서로 다른 칸에 쓰고 완료 수와 표시 문구만 잠금으로 직렬화한다.
struct CHARACTER_MODEL_BATCH final : public CLoading::IPreparation
{
	HRESULT Prepare(size_t index) override
	{
		if (Is_Cancelled(pCancellationRequested))
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.Model.Prepare");
		const auto& task = tasks[index];
		const matrix_t transform = XMLoadFloat4x4(&task.Transform);
		auto model =
			task.AnimationSet
				? CModel::Create(pDevice, pContext, task.Type, task.Description.meshPath.string().c_str(), transform)
				: CModel::Create(pDevice, pContext, task.Type, task.Description, transform);

		// 판단 1. 선택 세트의 빈 슬롯은 합치는 단계에서 진단하고 건너뛴다.
		if (!model)
		{
			return task.Optional ? S_OK : E_FAIL;
		}

		models[index] = std::move(model);

		if (Is_Cancelled(pCancellationRequested))
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		scoped_lock lock{progressMutex};
		++completedModelCount;

		if (progress)
		{
			progress->Update_Progress(completedModelCount, tasks.size(), task.AssetId);
		}

		return S_OK;
	}
	ComPtr<ID3D11Device> pDevice;
	ComPtr<ID3D11DeviceContext> pContext;
	const vector<CHARACTER_MODEL_TASK>& tasks;
	vector<unique_ptr<CModel>>& models;
	const atomic_bool* pCancellationRequested;
	CLoading::IModelProgress* progress;
	mutex progressMutex;
	size_t completedModelCount = 0u;

public:
	CHARACTER_MODEL_BATCH(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		const vector<CHARACTER_MODEL_TASK>& input,
		vector<unique_ptr<CModel>>& output,
		const atomic_bool* cancellation,
		CLoading::IModelProgress* reporter)
		: pDevice(move(device)), pContext(move(context)), tasks(input), models(output),
		  pCancellationRequested(cancellation), progress(reporter)
	{
	}
};

// 직업별 몸체·장비·무기·애니메이션 모델과 표현 문서를 임시 결과로 모은다.
HRESULT CLoading_Character::Prepare_Models(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint32_t iLevelIndex,
	const CHARACTER_CLASS_ID characterClass,
	const atomic_bool* pCancellationRequested,
	IModelProgress* progress,
	PREPARED_MODELS& staged,
	const AUTHORING_INPUT& authoring,
	shared_ptr<const PREPARED_PRESENTATION>& presentation,
	CLoading::CBatch& preparationBatch)
{
	if (nullptr == pDevice || nullptr == pContext || iLevelIndex >= ETOUI(LEVEL::END) ||
		!LostArk::Shared::Is_Supported_Playable_Character_Class(characterClass))
	{
		return E_INVALIDARG;
	}

	if (Is_Cancelled(pCancellationRequested))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	const CHARACTER_ACTOR_ENTRY* pActor = CActorCatalog::Find_Character(characterClass);
	const CHARACTER_PROTOTYPE_TAGS* pTags = CHARACTER_PROTOTYPE_TAGS::Find(characterClass);

	// 판단 1. pActor의 멤버 equipmentModels에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pActor || nullptr == pTags || pActor->runtimeStatus != "supported")
	{
		return E_FAIL;
	}

	if (pActor->equipmentModels.size() != pTags->iEquipmentCount || pActor->weaponModels.size() != pTags->iWeaponCount)
	{
		return E_FAIL;
	}

	// 차원술사의 몸체는 cm 단위로 변환한 자산이므로 기존 직업과 다른 배율을 사용한다.
	const f32_t characterScale =
		LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER == characterClass ? 0.01f : 0.0001f;
	const matrix_t characterTransform =
		XMMatrixScaling(characterScale, characterScale, characterScale) * XMMatrixRotationY(XMConvertToRadians(-90.f));

	// 마하라카의 선택 애니메이션이 없으면 해당 동작만 건너뛴다.
	const bool loadWaterGunSets = ETOUI(LEVEL::MAHARAKA) == iLevelIndex;
	vector<string> skippedWaterGunSets;
	const size_t prototypeCount = 1u + pTags->iEquipmentCount + pTags->iWeaponCount;
	const size_t totalModelCount = prototypeCount + pActor->animationSetModels.size() +
								   (loadWaterGunSets ? pActor->waterGunAnimationSetModels.size() : 0u);
	vector<CHARACTER_MODEL_TASK> tasks;
	tasks.reserve(totalModelCount);

	// 몸체를 첫 슬롯에 두고 나머지 세트를 카탈로그 순서대로 결합한다.
	if (!Capture_CharacterModel(
			tasks,
			pActor,
			pCancellationRequested,
			pTags->pBody,
			pActor->bodyModel,
			MODEL::ANIM,
			characterTransform))
	{
		return Is_Cancelled(pCancellationRequested) ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : E_FAIL;
	}

	for (const auto& animationSet : pActor->animationSetModels)
	{
		if (!Capture_CharacterModel(
				tasks,
				pActor,
				pCancellationRequested,
				nullptr,
				animationSet,
				MODEL::ANIM,
				characterTransform,
				true))
		{
			return Is_Cancelled(pCancellationRequested) ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : E_FAIL;
		}
	}

	if (loadWaterGunSets)
	{
		// 판단 2. skippedWaterGunSets에 넣을 값은 pActor->waterGunAnimationSetModels의 각 항목에서 가져온다.
		for (const auto& animationSet : pActor->waterGunAnimationSetModels)
		{
			error_code error;
			const auto path = CRuntimeAssetRoot::Resolve(animationSet);

			if (path.empty() || !std::filesystem::is_regular_file(path, error))
			{
				skippedWaterGunSets.push_back(animationSet + " reason=missing");
				continue;
			}

			if (!Capture_CharacterModel(
					tasks,
					pActor,
					pCancellationRequested,
					nullptr,
					animationSet,
					MODEL::ANIM,
					characterTransform,
					true))
			{
				return Is_Cancelled(pCancellationRequested) ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : E_FAIL;
			}

			tasks.back().Optional = true;
		}
	}

	const size_t equipmentBegin = tasks.size();

	for (size_t index = 0u; index < pTags->iEquipmentCount; ++index)
	{
		if (!Capture_CharacterModel(
				tasks,
				pActor,
				pCancellationRequested,
				pTags->Equipment[index],
				pActor->equipmentModels[index],
				MODEL::ANIM,
				characterTransform))
		{
			return Is_Cancelled(pCancellationRequested) ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : E_FAIL;
		}
	}

	for (size_t index = 0u; index < pTags->iWeaponCount; ++index)
	{
		if (!Capture_CharacterModel(
				tasks,
				pActor,
				pCancellationRequested,
				pTags->Weapons[index],
				pActor->weaponModels[index],
				MODEL::NONANIM,
				XMMatrixIdentity()))
		{
			return Is_Cancelled(pCancellationRequested) ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : E_FAIL;
		}
	}

	vector<unique_ptr<CModel>> models(tasks.size());
	CHARACTER_MODEL_BATCH batch{pDevice, pContext, tasks, models, pCancellationRequested, progress};

	if (progress)
	{
		progress->Update_Progress(0u, tasks.size(), tasks.front().AssetId);
	}

	const auto prepared = preparationBatch.Run(pDevice.Get(), tasks.size(), pCancellationRequested, batch);

	if (FAILED(prepared.result))
	{
		// 판단 3. prepared.failedTask를 tasks의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (prepared.failedTask < tasks.size() && prepared.result != HRESULT_FROM_WIN32(ERROR_CANCELLED))
		{
			OutputDebugStringA(
				("[Loading][Character] Model preparation failed: " + tasks[prepared.failedTask].AssetId + "\n")
					.c_str());
		}

		return prepared.result;
	}

	if (Is_Cancelled(pCancellationRequested))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	// 스퀘어홀 악기는 선택 소품이다. 파일이 없거나 디코딩에 실패해도 직업은 준비한다.
	unique_ptr<CModel> instrumentModel;

	if (const auto instrument = CSquareHoleInstrumentCatalog::Find(characterClass))
	{
		Engine::MODEL_ASSET_LOAD_DESC instrumentDesc;
		instrumentDesc.assetRoot = CRuntimeAssetRoot::Get_ResourceRoot();
		instrumentDesc.meshPath = CRuntimeAssetRoot::Resolve(instrument->strModelAssetId);
		error_code fileError;

		if (!instrumentDesc.assetRoot.empty() && !instrumentDesc.meshPath.empty() &&
			std::filesystem::is_regular_file(instrumentDesc.meshPath, fileError) && !fileError)
		{
			instrumentModel = CModel::Create(pDevice, pContext, MODEL::NONANIM, instrumentDesc, XMMatrixIdentity());

			if (!instrumentModel)
			{
				OutputDebugStringA(
					("[Loading][Character] Instrument model did not decode: " + instrument->strModelAssetId + "\n")
						.c_str());
			}
		}
		else
		{
			OutputDebugStringA(
				("[Loading][Character] Instrument model is absent: " + instrument->strModelAssetId + "\n").c_str());
		}
	}

	if (Is_Cancelled(pCancellationRequested))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	// 모델 읽기가 모두 끝나면 몸체에 애니메이션을 순서대로 결합한다.
	CModel* pBodyPalette = models.front().get();

	for (size_t index = 1u; index < equipmentBegin; ++index)
	{
		if (Is_Cancelled(pCancellationRequested))
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		if (tasks[index].Optional && !models[index])
		{
			skippedWaterGunSets.push_back(tasks[index].AssetId + " reason=load-failed");
			continue;
		}

		// 결합 전에 골격과 클립 이름의 충돌을 확인한다.
		if (FAILED(pBodyPalette->Attach_AnimationSet(*models[index])))
		{
			if (!tasks[index].Optional)
			{
				return E_FAIL;
			}

			skippedWaterGunSets.push_back(tasks[index].AssetId + " reason=attach-failed");
		}

		models[index].reset();
	}

	for (const auto& skipped : skippedWaterGunSets)
	{
		Write_EffectFailureDiagnostic(
			"maharaka.watergun",
			"kind=animset-skipped class=" + pActor->assetId + " set=" + skipped);
	}

	string authoredClipStatus;

	if (!CBoneAnimationDocument::Load_IntoModel(*pBodyPalette, pActor->assetId, authoredClipStatus))
	{
		OutputDebugStringA(("[AuthoredAnimation] " + authoredClipStatus + "\n").c_str());
	}

	for (size_t index = equipmentBegin; index < equipmentBegin + pTags->iEquipmentCount; ++index)
	{
		if (Is_Cancelled(pCancellationRequested))
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		const auto& pModel = models[index];
		bool requiresBodyPalette = false;

		// 차원술사 장비는 몸체와 본 순서, 부모 및 기본 변환이 같아야 한다.
		if (characterClass == LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER)
		{
			for (uint32_t mesh = 0; mesh < pModel->Get_NumMeshes(); ++mesh)
			{
				const auto* surface = pModel->Get_MaterialSurface(mesh);
				requiresBodyPalette =
					requiresBodyPalette ||
					(surface && surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
					 (surface->sourceCharacter.program == 6u || surface->sourceCharacter.program == 7u));
			}
		}

		if (requiresBodyPalette)
		{
			const auto boneNames = pModel->Get_BoneNames();
			bool compatible = pModel->Get_SkeletonHash() == pBodyPalette->Get_SkeletonHash() &&
							  boneNames == pBodyPalette->Get_BoneNames();

			for (uint32_t bone = 0; compatible && bone < boneNames.size(); ++bone)
			{
				matrix_t equipmentRest, bodyRest;
				compatible = pModel->Get_BoneParentIndex(bone) == pBodyPalette->Get_BoneParentIndex(bone) &&
							 pModel->Get_BoneRestLocalMatrix(bone, equipmentRest) &&
							 pBodyPalette->Get_BoneRestLocalMatrix(bone, bodyRest);

				for (uint32_t row = 0; compatible && row < 4u; ++row)
				{
					compatible = XMVector4Equal(equipmentRest.r[row], bodyRest.r[row]);
				}
			}

			if (!compatible)
			{
				return Fail_Loading("Character", "Equipment body palette mismatch: " + tasks[index].AssetId);
			}
		}
	}

	staged.reserve(prototypeCount + 1u);

	for (size_t index = 0u; index < tasks.size(); ++index)
	{
		if (!tasks[index].AnimationSet)
		{
			staged.emplace_back(tasks[index].Tag, std::move(models[index]));
		}
	}

	const bool hasInstrument = nullptr != instrumentModel;

	if (hasInstrument)
	{
		staged.emplace_back(CSquareHoleInstrumentCatalog::Get_ModelTag(characterClass), std::move(instrumentModel));
	}

	if (Is_Cancelled(pCancellationRequested))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	// Engine::CProfilerScope authoringScope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.Authoring.Prepare");
	auto documents = std::make_shared<PREPARED_PRESENTATION>();
	documents->HasSquareHoleInstrument = hasInstrument;
	vector<string> clips;
	clips.reserve(pBodyPalette->Get_NumAnimations());

	for (uint32_t index = 0u; index < pBodyPalette->Get_NumAnimations(); ++index)
	{
		if (const char_t* clip = pBodyPalette->Get_AnimationName(index))
		{
			clips.emplace_back(clip);
		}
	}

	documents->HasSkillBindings = CAnimationSkillBindingDocument::Load(
		pActor->assetId,
		characterClass,
		authoring.Skills,
		clips,
		documents->SkillBindings,
		documents->SkillStatus);

	if (Is_Cancelled(pCancellationRequested))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	documents->HasEffectCues = CAnimationEffectCueDocument::Load_WithCatalogSnapshot(
		pActor->assetId,
		clips,
		documents->EffectCues,
		documents->EffectStatus,
		authoring.EffectAssetIds);

	if (!authoring.FaceSliderRace.empty())
	{
		documents->HasFaceSliders =
			documents->FaceSliders.Load(authoring.FaceSliderRace.c_str(), documents->FaceSliderStatus);
	}

	if (Is_Cancelled(pCancellationRequested))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	const auto faceRoot = string("Character/") + pActor->assetId + "/FaceMorphs/" + pActor->assetId;
	const auto morphs = CRuntimeAssetRoot::Resolve(faceRoot + ".facemorphs");
	const auto mapping = CRuntimeAssetRoot::Resolve(faceRoot + ".facemorphmap");

	if (!morphs.empty() && !mapping.empty() && std::filesystem::exists(morphs) && std::filesystem::exists(mapping))
	{
		// Engine::CProfilerScope morphScope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.FaceMorph.Prepare");
		(void)documents->FaceMorphs.Initialize(*pBodyPalette, morphs, mapping);
	}

	presentation = std::move(documents);

	return Is_Cancelled(pCancellationRequested) ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : S_OK;
}

// 레벨 세대와 중복을 확인한 뒤 원형을 등록한다. 실패하면 준비 완료 기록도 지운다.
HRESULT CLoading_Character::Commit_Models(
	const uint32_t iLevelIndex,
	const CHARACTER_CLASS_ID characterClass,
	const uint64_t generation,
	PREPARED_MODELS& staged,
	const shared_ptr<const PREPARED_PRESENTATION>& presentation)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.Commit");
	scoped_lock lock{s_CharacterAssetMutex};

	if (s_ClassLevelGenerations[iLevelIndex] != generation)
	{
		return HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
	}

	const auto key = static_cast<uint8_t>(characterClass);

	if (s_ReadyClassesByLevel[iLevelIndex].contains(key))
	{
		return S_FALSE;
	}

	// 로딩 중에는 Loader가 단독으로, 직업 변경 시에는 메인 스레드의 Poll이 등록한다.
	if (!presentation)
	{
		return E_INVALIDARG;
	}

	// 판단 1. 완료 기록을 먼저 확보해 엔진 등록 직후의 추가 할당을 피한다.
	auto& ready = s_ReadyClassesByLevel[iLevelIndex];
	ready.emplace(key, presentation);

	const HRESULT result = CGameInstance::Get().Add_Prototypes(iLevelIndex, std::move(staged));

	if (FAILED(result))
	{
		ready.erase(key);
	}

	return result;
}

NS_END
