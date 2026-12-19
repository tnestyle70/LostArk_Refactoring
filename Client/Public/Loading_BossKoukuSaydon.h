#pragma once

#include "Loading.h"

// 쿠크 연출 모델·Action 바인딩·재생 자원 자료형과 게시본·draft 실행의 준비·승인 계약을 선언한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "PlayerHandGripTransform.h"
#include "KoukuAnimationData.h"
#include "GameplayDataRevision.h"

NS_BEGIN(Client)

// 복제된 액션이 사용할 클립과 재생 구간·속도·블렌딩 설정을 조회 결과로 전달한다.
struct KOUKU_SAYDON_ACTION_PRESENTATION final
{
	string strActionId;
	string strOccurrenceId;
	string strClip;
	uint32_t iStartOffsetMs = 0u;
	uint32_t iSourceStartMs = 0u;
	uint32_t iSourceEndMs = 0u;
	uint32_t iPlayMs = 0u;
	f32_t fPlayRate = 1.f;
	f32_t fAnimationRootVerticalScale = 1.f;
	bool_t bUnblendedBoneContact = false;
	bool_t bLoopToWindow = false;
	bool_t bHoldAtWindowEnd = false;
	uint32_t iBlendInMs = 0u;
	string strBlendFromClip;
	f32_t fBlendFromSourceMs = 0.f;
	vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> AnimationBlendWindows;
};

// 광대 변신의 몸체 원형은 클라이언트 캐릭터 정의와 같은 태그를 사용한다.
inline constexpr const wchar_t* KOUKU_CLOWN_BODY_PROTOTYPE_TAG = L"Prototype_Component_Model_KoukuSaydonClown";
// 광대 망치 모델과 부착 본은 변신 외형을 구성할 때 함께 사용한다.
inline constexpr const wchar_t* KOUKU_CLOWN_HAMMER_PROTOTYPE_TAG = L"Prototype_Component_Model_KoukuSaydonClownHammer";
inline constexpr const char* KOUKU_CLOWN_HAMMER_SOCKET_BONE = "bip001-r-hand";

// 카드 미로에서 사용할 망치의 모델과 소켓이다.
inline constexpr const wchar_t* KOUKU_MAZE_HAMMER_PROTOTYPE_TAG = L"Prototype_Component_Model_KoukuCardMazeHammer";
inline constexpr const char* KOUKU_MAZE_HAMMER_SOCKET_BONE = "bip001-r-hand";

// 선택 패턴과 뒤이어 생성할 자식 패턴·동시 실행 Bundle이 요구하는 재생 자원 목록이다.
struct KOUKU_SAYDON_PLAY_RESOURCES final
{
	vector<string> PatternIds, V1EffectIds, WorldInstanceIds, BossArchetypeIds;
	// 선택/자식 패턴의 typed mechanic trigger가 사용하는 상태 기반 WORLD 준비 범위.
	bool bUsesCardMaze = false;
	vector<pair<string, string>> V2Effects;
	// 한 그룹은 함께 생성할 월드 오브젝트 묶음이다. 같은 자산의 반복 소환도 각각 보관한다.
	vector<vector<string>> WorldSpawnGroups;
};

// 보스 도구가 준비한 두 JSON과 리비전을 함께 보관해 서버가 승인한 실행 자료를 식별한다.
struct KOUKU_SAYDON_DRAFT_PRODUCT final
{
	string PresentationJson, EncounterJson;
	uint32_t iSourceRevision = 0u;
	LostArk::Shared::GameplayDataRevision RowsRevision{};
};

// 쿠크 계열 보스의 모델 원형을 준비하고, 실행이 승인되면 해당 리비전의 액션·부착 정보를 제공한다.
class CLoading_BossKoukuSaydon final : public CLoading
{
public:
	// 목적 레벨의 원형 준비 기록과 이전 실행의 바인딩·도구 초안 승인 상태를 초기화한다.
	static void Begin_LevelLoad(uint32_t iLevelIndex);

	// 카드 미로에서 캐릭터 손에 붙일 망치 모델을 레벨에 준비한다.
	static HRESULT Ensure_MazeHammerPrototype(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iLevelIndex);

	// 광대 변신에 사용할 몸체와 망치 모델을 준비하고 기본 이동 클립을 확인한다.
	static HRESULT Ensure_ClownBodyPrototype(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iLevelIndex);

	// archetype ID와 보스 카탈로그의 표현 ID가 쿠크 계열 계약에 맞는지 확인한다.
	static bool_t Is_ArenaBossArchetype(string_view archetypeId);

	// 보스 몸체·객체와 정의된 무기의 원형을 준비한다. 해당 레벨에 같은 보스를 준비했으면 S_FALSE를 반환한다.
	static HRESULT Ensure_Prototypes(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t iLevelIndex,
		string_view archetypeId);

	// 쿠크 계열 보스의 archetype에 맞는 몸체 모델 태그를 구한다.
	static wstring Get_ModelPrototypeTag(string_view archetypeId);

	// 보스에 별도 무기 모델이 정의돼 있으면 그 모델의 태그를 반환한다.
	static wstring Get_WeaponModelPrototypeTag(string_view archetypeId);

	// 무기 모델을 보스 몸체에 부착할 소켓 본 이름을 반환한다.
	static const char_t* Get_WeaponSocketBone();

	// 복제된 보스를 생성할 때 쓰는 공통 게임 객체 원형 태그를 반환한다.
	static const wchar_t* Get_GameObjectPrototypeTag();

	// 복제된 보스의 액션 ID로 클립과 재생 구간을 찾는다. 리비전을 지정하면 일치하는 바인딩만 반환한다.
	static bool_t Try_Resolve_Action(
		string_view archetypeId,
		string_view actionId,
		KOUKU_SAYDON_ACTION_PRESENTATION& outPresentation,
		uint32_t expectedSourceRevision = 0u);

	// 보스·패턴·부착 슬롯에 맞는 손의 로컬 오프셋을 조회하고 지정된 리비전을 확인한다.
	static bool_t Try_Resolve_AttachmentGrip(
		string_view archetypeId,
		string_view patternId,
		LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot,
		PLAYER_HAND_GRIP_LOCAL_OFFSET& outOffset,
		uint32_t expectedSourceRevision = 0u);

	// 서비스가 마지막으로 기록한 준비·승인 상태 문구의 참조를 반환한다.
	static const string& Get_Status();

	// 보스 도구의 표현·전투 JSON과 gameplay 행을 검증해 읽기 전용 초안을 만든다. 실패 사유는 status로 전달한다.
	static shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> Prepare_DraftProduct(
		const string& presentationJson,
		const string& encounterJson,
		const string& gameplayRows,
		uint32_t sourceRevision,
		string& status);

	// 검증한 초안을 서버 승인 대기 상태에 보관한다.
	static bool Stage_DraftProduct(shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft, string& status);

	// 서버의 행 리비전과 실행 세대가 대기 중인 초안에 대응하는지 확인한다.
	static bool Authorize_DraftProduct(
		const LostArk::Shared::GameplayDataRevision& rowsRevision, uint32_t runEpoch, string& status);

	// 호출마다 보스 모델 하나의 바인딩 준비를 진행한다. 모두 준비된 호출에서 ready를 설정한다.
	static bool Prepare_ProductBindings(
		uint32_t levelIndex,
		uint32_t sourceRevision,
		bool& ready,
		string& status,
		shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft = {});

	// 게시본 또는 승인된 초안의 리비전과 실행 세대를 검증한 뒤 실행에 쓸 바인딩을 확정한다.
	static bool Admit_RunProduct(
		uint32_t levelIndex,
		uint32_t sourceRevision,
		const LostArk::Shared::GameplayDataRevision& rowsRevision,
		uint32_t runEpoch,
		string& status);

	// 복제 이벤트의 소스·행 리비전 및 실행 세대가 현재 승인된 실행과 같은지 확인한다.
	static bool Matches_AdmittedRun(
		uint32_t sourceRevision, const LostArk::Shared::GameplayDataRevision& rowsRevision, uint32_t runEpoch);

	// 실행에 승인된 초안을 읽기 전용 공유 포인터로 반환한다. 게시본 실행이면 빈 포인터다.
	static shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> Get_AdmittedDraftProduct();

	// 선택한 패턴·Bundle과 그 하위 패턴이 재생 중 요구할 자원을 수집해 output에 전달한다.
	static bool Collect_CompletePlayResources(
		const vector<string>& patternIds,
		const vector<string>& bundleIds,
		uint32_t sourceRevision,
		KOUKU_SAYDON_PLAY_RESOURCES& output,
		string& status,
		shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft = {});

	// 지정한 레벨과 소스 리비전의 게시 바인딩을 다시 적용하고 결과를 status에 남긴다.
	static bool_t Reload_ProductBindings(uint32_t levelIndex, uint32_t expectedSourceRevision, string& status);
};

NS_END
