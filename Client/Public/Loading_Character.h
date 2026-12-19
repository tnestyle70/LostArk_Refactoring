#pragma once

#include "Loading.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketType.h"
#include "Loading_CharacterSkillBinding.h"
#include "Loading_CharacterEffectCue.h"
#include "Loading_CharacterFaceSlider.h"
#include "FaceMorphApplier.h"

NS_BEGIN(Engine)
class CPrototype;
NS_END

NS_BEGIN(Client)

// Loader는 입장할 직업의 원형을 미리 등록한다. 입장 뒤 직업 변경과 원격 캐릭터 생성도 같은 준비·등록 함수를 사용한다.
class CLoading_Character final : public CLoading
{
public:
	// 워커가 읽는 직업별 입력과 진행 통지. 입력 사본은 준비가 끝날 때까지 공유한다.
	struct AUTHORING_INPUT;

	// 직업 원형과 함께 확정된다. 캐릭터가 스킬 동작·이펙트·얼굴 표현을 설정할 때 레벨과 직업으로 조회한다.
	struct PREPARED_PRESENTATION final
	{
		ANIMATION_SKILL_BINDING_DOCUMENT SkillBindings;
		ANIMATION_EFFECT_CUE_DOCUMENT EffectCues;
		FACE_SLIDER_DOCUMENT FaceSliders;
		CFaceMorphApplier FaceMorphs;
		bool HasSkillBindings = false, HasEffectCues = false, HasFaceSliders = false;
		// 스퀘어홀 연주 소품은 해당 직업 모델까지 준비된 경우에만 사용한다.
		bool HasSquareHoleInstrument = false;
		string SkillStatus, EffectStatus, FaceSliderStatus;
	};

public:
	CLoading_Character& operator=(const CLoading_Character&) = delete;
	CLoading_Character() = default;
	~CLoading_Character();
	CLoading_Character(const CLoading_Character&) = delete;

public:
	// 레벨 입장 준비. Initialize에서 입력을 고정하고 Ready_PlayableCharacters에서 원형을 등록한다.
	static shared_ptr<const AUTHORING_INPUT> Capture_AuthoringInput(CHARACTER_CLASS_ID characterClass);
	static void Begin_LevelLoad(uint32_t iLevelIndex);
	static HRESULT Ensure_Prototypes(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t iLevelIndex,
		CHARACTER_CLASS_ID characterClass,
		const atomic_bool* pCancellationRequested = nullptr,
		IModelProgress* progress = nullptr,
		const shared_ptr<const AUTHORING_INPUT>& authoringInput = {},
		CLoading::CBatch* preparationBatch = nullptr);

	// 입장 후 사용할 데이터. 이미 준비한 직업은 저장된 표현을 읽고 스킬 바인딩 수정은 새 사본으로 반영한다.
	static bool_t Is_Ready(uint32_t iLevelIndex, CHARACTER_CLASS_ID characterClass);
	static shared_ptr<const PREPARED_PRESENTATION> Get_PreparedPresentation(
		uint32_t level, CHARACTER_CLASS_ID characterClass);
	static void Update_PreparedSkillBindings(
		uint32_t level, CHARACTER_CLASS_ID characterClass, const ANIMATION_SKILL_BINDING_DOCUMENT& document);

	// 선택창 또는 복제 담당자가 직업 하나를 준비한다. 메인 스레드의 Poll이 여전히 필요한 결과만 등록한다.
	HRESULT Begin_AsyncPreparation(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t iLevelIndex,
		CHARACTER_CLASS_ID characterClass);
	bool_t Poll_AsyncPreparation(bool_t commitWanted, HRESULT& outResult, string& outStatus);
	void Cancel_AsyncPreparation();
	bool_t Is_Preparing() const noexcept
	{
		return m_Worker.joinable();
	}

	// 전환 담당자가 모든 직업 준비에 취소를 요청하고 작업 종료를 확인한다.
	static void Cancel_AllAsyncPreparations();
	static bool_t Has_ActivePreparations();

private:
	using PREPARED_MODELS = vector<pair<wstring, unique_ptr<Engine::CPrototype>>>;
	// Loading_CharacterPrototype.cpp에서 직업별 모델을 준비하고 같은 레벨 세대에만 등록한다.
	static HRESULT Prepare_Models(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t iLevelIndex,
		CHARACTER_CLASS_ID characterClass,
		const atomic_bool* pCancellationRequested,
		IModelProgress* progress,
		PREPARED_MODELS& staged,
		const AUTHORING_INPUT& authoring,
		shared_ptr<const PREPARED_PRESENTATION>& presentation,
		CLoading::CBatch& preparationBatch);
	static HRESULT Commit_Models(
		uint32_t iLevelIndex,
		CHARACTER_CLASS_ID characterClass,
		uint64_t generation,
		PREPARED_MODELS& staged,
		const shared_ptr<const PREPARED_PRESENTATION>& presentation);

	// 직업별 표현과 레벨 세대는 같은 잠금으로 보호한다. 레벨을 다시 열면 이전 워커의 등록을 거절한다.
	static mutex s_CharacterAssetMutex;
	static unordered_map<uint32_t, unordered_map<uint8_t, shared_ptr<const PREPARED_PRESENTATION>>>
		s_ReadyClassesByLevel;
	static unordered_map<uint32_t, uint64_t> s_ClassLevelGenerations;

	// 서비스 인스턴스는 직업 한 건의 워커를 소유한다. 전체 취소 목록은 약한 참조로만 추적한다.
	struct ASYNC_PREPARATION;
	static mutex s_AsyncJobsMutex;
	static vector<weak_ptr<ASYNC_PREPARATION>> s_AsyncJobs;
	shared_ptr<ASYNC_PREPARATION> m_AsyncPreparation;
	thread m_Worker;

};

NS_END
