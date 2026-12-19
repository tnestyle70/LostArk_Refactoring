#pragma once

// 목적지의 원형을 준비하는 동안 CLevel_Loading은 진행 사본과 최종 결과를 조회한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Loading.h"
#include "Loading_Character.h"
#include "Loading_MapScope.h"
#include "Network/PacketType.h"

NS_BEGIN(Client)

// 맵·배경·시퀀스 준비 함수는 목적지의 Area와 범위를 참조로 빌려 읽는다.
struct CLIENT_LEVEL_DESCRIPTOR;
class CEffectLoadPreparationJob;

// 레벨 워커는 원형을 등록하고, 메인 스레드는 이펙트 반영과 다음 레벨 전환을 맡는다.
class CLoader final : public CLoading, private CLoading::IModelProgress
{
public:
	// 메인 스레드가 한 번에 받아 가는 진행 사본이다. 읽은 뒤에는 잠금을 소유하지 않는다.
	struct PROGRESS_SNAPSHOT final
	{
		string strStatus;
		size_t iCompleted = 0u;
		// 0이면 전체 작업량이 아직 정해지지 않았다. 화면은 총량이 있을 때만 완료 비율을 계산한다.
		size_t iTotal = 0u;

		// 마지막으로 문구가 바뀐 후 경과한 시간이다. 단위는 밀리초다.
		uint64_t iElapsedMs = 0u;

		// 목적지 전체에서 현재 단계가 차지하는 위치다. 첫 단계 전의 번호는 0이다.
		size_t iPhaseIndex = 0u;
		size_t iPhaseCount = 0u;
	};

private:
	// 메인 스레드에서 모은 입력은 두 워커가 실행되는 동안 바뀌지 않는다.
	// Initialize가 작업자를 만들기 전에 목적 레벨에 필요한 직업의 저작 입력을 확보한다.
	// 작업을 시작한 뒤 외부에서 선택을 바꾸어 한 로드에 다른 입력이 섞이지 않게 한다.
	HRESULT Capture_CharacterInputs(LEVEL eNextLevelID);
	HRESULT Capture_MaharakaAvatars();
	HRESULT Start_Workers();

public:
	// S_FALSE면 워커가 준비 중이고 S_OK면 모든 준비가 끝났다. 실패하면 워커가 기록한 HRESULT를 돌려준다.
	// CLevel_Loading::Update는 프레임에 한 번 읽은 HRESULT로 진행 표시를 계속할지, 활성화
	// 준비로 넘어갈지, 실패를 복구할지 결정한다.
	HRESULT Get_Result() const
	{
		return m_iResult.load(memory_order_acquire);
	}

	PROGRESS_SNAPSHOT Get_ProgressSnapshot() const;
	shared_ptr<CEffectLoadPreparationJob> Get_EffectLoadJob() const
	{
		return m_pEffectLoadJob;
	}

#ifdef _DEBUG
	// CLevel_Loading::Render가 현재 진행 문구를 디버그 창 제목에 표시한다.
	void Print_Text();
#endif

public:
	// 레벨 워커가 목적지와 이펙트를 준비한 뒤 최종 HRESULT를 한 번 공개한다.
	HRESULT Start_Loading();

private:
	// 레벨과 이펙트를 병렬로 준비할 수 없는 장치에서는 레벨 워커가 두 작업을 순서대로 수행한다.
	// Start_Workers가 시작한 Start_Loading 작업자가 목적지에 맞는 준비를 호출한다.
	// 완료 HRESULT를 기록하고 읽는 경로가 있으므로 로딩 화면에서 이 준비 함수를 직접 실행하지 않는다.
	HRESULT Start_LevelLoading();
	void Run_EffectWorker();
	HRESULT Start_EffectLoading();

private:
	// 레벨 준비 함수의 지역 객체다. Commit에 도달하기 전에 빠져나가면 해당 레벨의 자원 슬롯을 비운다.
	class CLevelResourceRollbackScope;

	// Start_LevelLoading은 목적지에 해당하는 준비 함수 하나만 실행한다.
	HRESULT Ready_For_Lobby();
	HRESULT Ready_For_CharacterSelect();
	HRESULT Ready_For_Bern();
	HRESULT Ready_For_ValtanArena();
	HRESULT Ready_For_KoukuSaydonArena();
	HRESULT Ready_For_Development();
	HRESULT Ready_For_Maharaka();
	HRESULT Ready_For_Colosseum();

	// 캐릭터 선택 화면에만 필요한 단계
	void Ready_CharacterSelectNpcPresentation(uint32_t iLevelIndex);
	HRESULT Ready_CharacterSelectClasses(uint32_t iLevelIndex);
	void Ready_CharacterSelectVehicles(uint32_t iLevelIndex);
	HRESULT Ready_CharacterSelectBackgrounds(uint32_t iLevelIndex, const CLIENT_LEVEL_DESCRIPTOR& entry);

private:
	// 여러 목적지가 공유하는 맵·내비게이션
	HRESULT Ready_RequiredMap(uint32_t iLevelIndex, const CLIENT_LEVEL_DESCRIPTOR& entry);
	// 이 호출에서 CLoading_Map 하나를 만들고 단계별 결과와 취소를 확인한다.
	HRESULT Ready_MapArea(
		uint32_t iLevelIndex, const string& areaId, const MAP_LOAD_SCOPE& loadScope = {}, bool_t prepareMapCore = true);

	// 맵 렌더링·카메라·배치물 원형
	HRESULT Ready_MapAuthoringCore(uint32_t iLevelIndex);
	HRESULT Ready_Camera_Prototype(uint32_t iLevelIndex);
	HRESULT Ready_DeployPropCore(uint32_t iLevelIndex);
	HRESULT Ready_DeployPropArea(uint32_t iLevelIndex, const string& areaId);

	// 같은 Area와 범위의 연출 문서를 준비한다. 문서 준비에 실패했을 때 취소 요청이 있으면 취소 코드를 돌려준다.
	HRESULT Ready_OptionalWorldSequence(uint32_t iLevelIndex, const CLIENT_LEVEL_DESCRIPTOR& entry);

	// 입장 승인 직업 하나와 선택 화면의 전체 직업 목록은 같은 원형 등록 과정을 거친다.
	HRESULT Ready_PlayableCharacter(uint32_t iLevelIndex);
	HRESULT Ready_PlayableCharacters(uint32_t iLevelIndex, span<const CHARACTER_CLASS_ID> characterClasses);
	HRESULT Ready_Character_Shared_Prototypes(uint32_t iLevelIndex);

	// 레이드별 필수 보스와 선택적으로 표시할 공통 소환 연출을 준비한다.
	HRESULT Ready_ValtanPresentation(uint32_t iLevelIndex);
	HRESULT Ready_KoukuSaydonPresentation(uint32_t iLevelIndex);
	void Ready_EstherSummonPresentation(uint32_t iLevelIndex);

	// Debug 애니메이션 미리보기용 모델·애니메이션·무기를 준비한다. Release에서는 S_OK를 돌려준다.
	HRESULT Ready_AnimationPreviewModels(uint32_t iLevelIndex);

private:
	// 목적지의 전체 단계 수를 지정하고 현재 단계 번호를 0으로 되돌린다.
	void Declare_Phases(size_t iCount);
	void Add_Phases(size_t iCount);

	// 문구가 있으면 다음 단계로 넘어가고 수량 표시를 초기화한다. 문구가 바뀌면 경과 시간 측정을 다시 시작한다.
	void Set_Status(const tchar_t* pStatus);

	// 현재 단계 번호를 유지하면서 완료량과 전체량을 기록한다. 총량이 0이면 수량 표시를 끈다.
	void Set_DeterminateStatus(const tchar_t* pStatus, size_t iCompleted, size_t iTotal);
	// 호출자가 진행 잠금을 보유한 상태에서 문구가 바뀔 때만 경과 시간의 기준을 갱신한다.
	void Update_StatusTextLocked(const tchar_t* pStatus);
	void Set_CharacterProgressTitle(size_t classIndex, size_t classCount, CHARACTER_CLASS_ID characterClass);
	void Update_Progress(size_t completed, size_t total, const string& assetId) override;
	void Copy_Status(tchar_t* pOutput, size_t outputCount) const;

private:
	// 워커와 자식 작업은 같은 취소 요청을 확인한다.
	void Request_Cancellation() noexcept;
	bool_t Is_CancellationRequested() const noexcept;

private:
	// 로딩 시작 전에 고정하는 입력. 목적지, 마하라카 외형 ID, 승인 직업과 직업별 읽기 전용 저작 사본이다.
	LEVEL m_eNextLevelID = LEVEL::END;
	vector<string> m_MaharakaAvatarVisualSetIds;
	CHARACTER_CLASS_ID m_ePreparedCharacterClass = CHARACTER_CLASS_ID::END;
	unordered_map<CHARACTER_CLASS_ID, shared_ptr<const CLoading_Character::AUTHORING_INPUT>> m_CharacterAuthoringInputs;

	// 모델·이펙트 준비에 쓰는 별도의 자식 작업 배치. Free가 필요할 때 각 배치의 동기 I/O도 취소한다.
	// 레벨 워커가 Run 전에 한 번 설정한다. 모델 작업이 모두 합류할 때까지 읽기 전용이다.
	wstring m_ModelProgressTitle;
	CBatch m_ModelBatch;
	CBatch m_EffectBatch;

	// 화면 진행 정보. 문구·수량·단계·시각은 같은 mutex로 보호해 한 프레임에 함께 읽는다.
	tchar_t m_szLoadingText[MAX_PATH] = {};
	mutable mutex m_StatusMutex;
	size_t m_iProgressCompleted = 0u;
	size_t m_iProgressTotal = 0u;
	size_t m_iPhaseIndex = 0u;
	size_t m_iPhaseCount = 0u;
	chrono::steady_clock::time_point m_ProgressPhaseStarted = chrono::steady_clock::now();

	// 메인 스레드가 읽을 최종 결과는 S_FALSE로 시작한다. 독립 이펙트 워커의 결과는 레벨 워커가 합류한 뒤 소비한다.
	atomic<HRESULT> m_iResult = S_FALSE;
	atomic<HRESULT> m_iEffectResult = E_PENDING;

	// 준비 루프와 자식 배치가 확인하는 협력 취소 플래그다.
	atomic_bool m_isCancellationRequested = false;

	// 로딩 화면과 이펙트 워커가 요청·결과를 교환하는 공유 작업이다. 사용하는 경우 워커 시작 전에 연다.
	shared_ptr<CEffectLoadPreparationJob> m_pEffectLoadJob;

	// 워커가 참조하는 데이터보다 뒤에 선언한다. Free가 두 워커를 모두 회수한 뒤 데이터를 정리한다.
	thread m_EffectWorker;
	thread m_LevelWorker;

private:
	CLoader(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	~CLoader();
	// 로딩 작업의 취소 신호, 작업자 스레드와 완료 결과를 생성한 로더 한 곳에서 회수한다.
	CLoader(const CLoader&) = delete;
	CLoader& operator=(const CLoader&) = delete;
	// 이펙트 작업을 열지 않는 호출도 같은 입력 검증과 워커 시작 순서를 따른다.
	HRESULT Initialize(LEVEL eNextLevelID);
	// 목적지와 이펙트 세대·리비전을 검증하고 직업·외형 입력을 고정한 뒤 워커를 시작한다.
	HRESULT Initialize(LEVEL eNextLevelID, uint64_t iEffectLoadJobEpoch, uint64_t iEffectCatalogRevision);
	// 취소 후 5초, 동기 I/O를 취소한 뒤 추가 5초 기다린다. 재시간 초과는 프로세스를 종료한다.
	void Free();
	// 초기화에 성공한 로더의 단독 소유권을 돌려준다. 실패하면 지역 로더가 워커를 정리하고 nullptr를 돌려준다.
	static unique_ptr<CLoader> Create(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		LEVEL eNextLevelID,
		uint64_t iEffectLoadJobEpoch = 0u,
		uint64_t iEffectCatalogRevision = 0u);
};

NS_END
