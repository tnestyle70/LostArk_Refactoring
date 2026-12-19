#pragma once

// 월드 시퀀스의 재생 상태·배치·자원 수명과 시간 샘플링·편집 반영·앵커 조회 계약을 정의한다.

#include "Client_Defines.h"
#include "DeployPropRuntime.h"
#include "Loading_MapCatalog.h"
#include "MapAssetManager.h"
#include "WorldSequenceDocument.h"

NS_BEGIN(Engine)

class CModel;

NS_END

NS_BEGIN(Client)

class CWorldSequenceObject;
class CActorObject;
class CClientReplication;
class EFFECT_V2_CATALOG_SNAPSHOT;
struct EFFECT_DOCUMENT_DESC;
struct EFFECT_WORLD_PREVIEW_TARGET;
struct SAYDON_WEAPON_REPLACEMENT;
struct SAYDON_HAT_REPLACEMENT;

// ScenePresentation.cpp의 CScenePresentation::Render_Subtitles에서 참조하는 자료형이다.
struct WORLD_SEQUENCE_SUBTITLE_SAMPLE final
{
	string instanceId, subtitleTrackId, text, position;
	float3_t worldPosition{};
};

/* 저작된 월드 시퀀스는 맵 도구 미리보기와
   제품 레벨이 같은 플레이어에서 평가한다.
   플레이어는 문서를 읽어 표현하고 게임플레이
   사유를 소유한 호출부가 시작과 중지를
   결정한다. */
class CWorldSequencePlayer final
{
public:
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_BingoBombs에서 지역 선언에 쓰는 형식이다.
	struct OBJECT_PLACEMENT final
	{
		// 배치의 위치·회전·배율 성분이 모두 같아야 같은 월드 시퀀스 배치로 판단한다.
		bool operator==(const OBJECT_PLACEMENT& other) const
		{
			return position.x == other.position.x && position.y == other.position.y && position.z == other.position.z &&
				   rotationDegrees.x == other.rotationDegrees.x && rotationDegrees.y == other.rotationDegrees.y &&
				   rotationDegrees.z == other.rotationDegrees.z && scale.x == other.scale.x &&
				   scale.y == other.scale.y && scale.z == other.scale.z;
		}
		float3_t position{};
		float3_t rotationDegrees{};
		float3_t scale{1.f, 1.f, 1.f};
	};

	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects에서 지역 선언에 쓰고, CWorldSequencePlayer::Get_EmissionAnchor에서 매개변수로 받는다.
	struct PLAYER_ANCHOR
	{
		uint64_t entityId = 0;
		float4x4_t world{};
		bool_t emissionOverride = false;
		bool_t liveBossAnchor = false;
		shared_ptr<Engine::CModel> bodyModel;
	};
	// MapTool_Cutscenes.cpp의 CMapTool::Play_MarioIntro에서 지역 선언에 쓰고, WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play에서 매개변수로 받는다.
	struct TARGET_SET final
	{
		using POST_TRANSFORM = function<bool_t(const string&, f32_t, float4x4_t&, string&)>;

		// 도구가 원본 시각을 앞뒤로 이동해도 같은 피벗과 시작 각도에서 회전을 계산한다.
		struct EFFECT_ROTATION final
		{
			void Sample(const string& selected, f32_t sourceMs, float4x4_t& out) const;
			string instanceId;
			float3_t pivot;
			f32_t startYawDegrees;
			f32_t direction;
			f32_t secondsPerTurn;
		};
		shared_ptr<CActorObject> Resolve_PreviewNpc(const string& placementId) const;
		bool_t Sample_EffectPostTransform(
			const string& instanceId, f32_t sourceMs, optional<float4x4_t>& post, string& status) const;

		// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_MarioIntro
		// pCatalog가 유효한 경우 그리고 pPlacements가 유효한 경우 그리고 pDeployRuntime가 유효한 경우 true를 반환한다.
		bool_t Is_Complete() const noexcept
		{
			return nullptr != pCatalog && nullptr != pPlacements && nullptr != pDeployRuntime;
		}

		uint32_t levelIndex = {};
		const CMapAssetCatalog* pCatalog = nullptr;
		vector<MAP_RUNTIME_PLACED_ENTRY>* pPlacements = nullptr;
		CDeployPropRuntime* pDeployRuntime = nullptr;
		ComPtr<ID3D11Device> device;
		ComPtr<ID3D11DeviceContext> context;
		// 레벨이 소유한 준비 객체는 호출하는 동안만 빌린다. 활성 복제본은
		// 별도 반환 토큰을 보관해 레벨 해제 뒤 소유자를 역참조하지 않는다.
		CWorldSequencePlayer* objectPreparationOwner = nullptr;
		// MapTool은 CMainApp이 Update 뒤의 일반 이펙트 적용을 마친 후
		// 샘플한다. 편집 프레임을 탐색하기 전 방금 생성된 월드 루트만 추가로 적용할 수 있다.
		bool_t bCommitWorldRootEffectsAfterSpawn = false;
		function<vector<PLAYER_ANCHOR>()> playerAnchors;
		// 레벨 안에서는 해당 레벨의 복제 상태를 빌린다. 수명이 더 긴 맵 도구는 매번 활성 레벨을 찾는다.
		variant<LEVEL, const CClientReplication*> previewNpcSource = LEVEL::END;
		// 현재 몸체(BODY)의 본 자세다. 투사체가 발사될 때 고정한 원점과 별도로 조회한다.
		function<bool_t(const string&, const string&, PLAYER_ANCHOR&, string&)> bossAnchor;
		// 해당 occurrence에서 생성된 시점의 실제 경과 시간(밀리초)으로 그때 고정된 월드 원점을 조회한다.
		function<bool_t(f32_t, float4x4_t&)> objectEmissionAnchor;
		// 오브젝트의 원본 시계에 맞춰 샘플하는 표현 전용 후처리 변환이다. 이펙트는
		// 현재의 후처리 변환을 사용하되 이미 생성한 항목의 과거 원점은 보존한다.
		POST_TRANSFORM objectWorldPostTransform;
		// 부착된 월드 오브젝트의 이펙트에만 objectWorldPostTransform을
		// 대신할 변환을 줄 수 있다. 모델 자세는 그대로 둔다.
		POST_TRANSFORM objectEffectPostTransform;
		optional<EFFECT_ROTATION> effectRotation;
	};

	/* 인스턴스 시작 때 실제 배치 자세를 기준으로 저장한다. 매 샘플을
	   이 기준과 합성해 프레임마다 변환 오차가 누적되지 않게 한다. */
	// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play에서 지역 선언에 쓰고, CWorldSequencePlayer::Apply_Instance에서 매개변수로 받는다.
	struct PLACEMENT_BASELINE final
	{
		uint64_t placementId = {};
		MAP_PLACEMENT_RECORD record;
		bool_t runtimeVisible = false;
		bool_t restoreRuntimeVisible = false;
	};

	/* 실행 파일 옆에 게시된 런타임 문서를 읽는다. 이
	   레벨이 실제 생성한 배치와 Deploy 오브젝트에
	   맞는지 검증하므로 현재 대상 집합이 필요하다. */
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CWorldSequencePlayer& operator=(const CWorldSequencePlayer&) = delete;
	// CWorldSequencePlayer의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CClassSelectionPresentation::Start_Phase(ClassSelectionPresentation.cpp), CEffectAuthoringSequencer::Select_MaharakaWorldEffect(EffectAuthoringSequencer.cpp), CKoukuSaydonPresentationPlayer::Begin_BundlePreview(KoukuSaydonPresentationPlayer.cpp)에서 이 형식의 소유 객체를 생성한다.
	CWorldSequencePlayer() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CWorldSequencePlayer(const CWorldSequencePlayer&) = delete;
	~CWorldSequencePlayer();

	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_MarioIntro
	bool_t Load_Area(const string& areaId, const TARGET_SET& targets);
	// 로더가 승인된 맵·Deploy 프로토타입에 맞춰 파싱·검증한다.
	// 대기 중인 Area는 하나이며 다음 준비가 교체하고 활성화가 한
	// 번만 소비한다. 취소된 준비 결과는 게시하지 않는다.
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_Maharaka (areaId에 pEntry->pMapAreaId 전달)
	// reason의 값을 출력 참조 status로 옮긴다.
	static bool_t Prepare_AreaLoad(
		uint32_t levelIndex,
		const string& areaId,
		const MAP_LOAD_SCOPE& loadScope,
		string& status,
		const atomic_bool* cancellation = nullptr);
	// 제품 활성화는 로더의 준비 결과만 사용한다. 준비가 실패하거나
	// 없으면 이 플레이어의 기존 문서를 유지하고 원인을 돌려준다.
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Load_PreparedArea(const string& areaId, const TARGET_SET& targets);
	// 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation
	// 출력 outTargets의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	static bool_t Try_CollectPreparedAreaV1EffectTargets(
		uint32_t levelIndex, const string& areaId, vector<string>& outTargets);
	// 로더가 승인한 CPU 스냅샷을 조회한다. 조회 시 파일 I/O나 GPU 작업은 수행하지 않는다.
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> Find_PreparedLeafSnapshot(const string& leafId) const;
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_CardMiroMarch
	bool_t Set_Document(const CWorldSequenceDocument& document, const TARGET_SET& targets, string& status);
	// 서버 시계가 시작되기 전에 오브젝트만 담은 불변 WORLD 부분집합을 준비한다.
	// 일반 배치와 Deploy 대상은 캐시 없이 기존 검증 경로를 사용한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CompletePlayResources
	bool_t Prepare_PlaybackSubset(const string& root, const TARGET_SET& targets, string& status);
	// Reuse the source's exact admitted subset when target identities still match;
	// 대상이 달라졌으면 기존 Build_PlaybackSubset과 Set_Document 경로를 사용한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (root에 play.strSequenceInstanceId 전달)
	bool_t Set_PlaybackSubset(
		const CWorldSequencePlayer& source, const string& root, const TARGET_SET& targets, string& status);
	// 편집기 미리보기는 기존 월드 루트·배우 본·원본 시계를 공유한다. 교체할
	// 항목을 모두 준비한 뒤 적용해 편집 실패 시 현재 미리보기를 유지한다.
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Refresh_Effects
	bool Preview_EffectDocument(const EFFECT_DOCUMENT_DESC& document, const TARGET_SET& targets, string& status);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview_MaharakaWorldEffect
	bool Preview_EffectSelection(
		const EFFECT_DOCUMENT_DESC& full,
		const EFFECT_DOCUMENT_DESC& selected,
		const vector<string>& drawElementIds,
		const string& effectTrackId,
		const TARGET_SET& targets,
		string& status);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_ClearCinematicEffectPreviews
	// Commit_EffectPreviews에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Clear_EffectPreviews(string& status);
	// 편집 초안도 Set_Document와 같은 검증·중지 절차를
	// 사용한다. 리소스 입력이 같으면 준비된 모델을 유지해 키나 클립 하나를
	// 바꿔도 40 MB 몸체와 애니메이션 세트를 다시 읽지 않는다.
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Prepare_EditorCutsceneWorld
	bool_t Replace_DocumentKeepingModels(
		const CWorldSequenceDocument& document, const TARGET_SET& targets, string& status);
	// Movie 저작자가 주 스레드에서 정본/재생 사본의 기존 TRS 키만 교체한다.
	// 시간·표시·slot 구조를 보존하고 실패 시 문서를 유지하며, 같은 시각의 재평가는 호출자가 맡는다.
	// 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Apply_AuthoringBox
	bool_t Patch_TransformTrack(const string& sequenceId, const WORLD_SEQUENCE_TRACK& track, string& status);
	// 한 요청에서 같은 문서를 독립 시계 여러 개로 준비할 수 있다. 대상 읽기와
	// 검증은 한 번만 하고 모든 사본을 준비한 뒤 기존 플레이어들을 교체한다.
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Set_Document (반환값을 admitted에 저장)
	static bool_t Set_DocumentBatch(
		const CWorldSequenceDocument& document,
		const TARGET_SET& targets,
		const vector<CWorldSequencePlayer*>& players,
		string& status);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview (instanceId에 world->strSequenceInstanceId 전달)
	bool_t Prepare_InstanceResources(const string& instanceId, const TARGET_SET& targets);
	// 기존 Prototype/Clone/Layer 경로로 숨긴 복제본을 준비한다. 중지나
	// 재생 완료 시 풀에 반환해 다음 occurrence가 사용한다. 준비 실패 시 이전 풀을 보존한다.
	// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_PrepareGateObjects (instanceId에 count.first 전달)
	bool_t Prewarm_ObjectInstances(const string& instanceId, uint32_t copies, const TARGET_SET& targets);
	// 반환값이 true여도 준비는 진행 중일 수 있다. 전체 예산을 먼저 검사하고 한 번에
	// 숨긴 복제본을 최대 하나씩 만든다. 요청 수량에 도달하면 ready가 true가 된다.
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CardMazeResources
	// Prewarm_ObjectInstancesInternal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Prewarm_ObjectInstancesStep(
		const string& instanceId, uint32_t copies, const TARGET_SET& targets, bool_t& ready);
	// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_PrepareGateObjects
	bool_t Prewarm_HiddenObjectPose(const string& instanceId, f32_t elapsedMs, const TARGET_SET& targets);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Try_GetPresentationBossAnchor
	static bool_t Resolve_BossBoneAnchor(
		const shared_ptr<Engine::CModel>& model,
		const float4x4_t& root,
		const string& bone,
		PLAYER_ANCHOR& out,
		string& status);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Set_DocumentBatch
	static void Collect_ValidationTargets(
		const TARGET_SET& targets, WORLD_SEQUENCE_PLACEMENT_MAP& placements, WORLD_SEQUENCE_DEPLOY_MAP& deploy);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	// m_Active에 원소가 있으면 true를 반환한다.
	bool_t Has_ActiveInstances() const
	{
		return !m_Active.empty();
	}
	// 표현 컨트롤러가 원본 형식의 매개변수를 조립하고 지정된 Object
	// 복제본에만 상수를 적용한다. 공유 프로토타입은 유지한다.
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_MaterialsAndLights
	bool_t Set_ObjectMaterialConstants(
		const string& instanceId,
		const string& slotId,
		const string& materialName,
		const Engine::MODEL_SOURCE_CHARACTER_PARAMETERS& parameters);
	// 마지막으로 성공한 월드 시각의 읽기 전용 샘플을 추가한다. Object가
	// 숨겨졌거나 없으면 그 배우에 연결된 말풍선 자막만 생략한다.
	// 대표 호출 위치 · MapTool.h의 CMapTool::Collect_WorldSequenceSubtitles
	void Collect_Subtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& out) const;

	/* emissionIndex는 저작 방출 목록의 행을 고른다. 시드 기반
	   방출기는 단일 오브젝트 계약을 유지해 인덱스 0에만 응답한다. */
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Try_GetSequencePivot
	bool_t Try_GetObjectPivot(
		const string& instanceId,
		float4x4_t& out,
		uint32_t emissionIndex = 0u,
		const string& bone = {},
		bool_t boneRotation = false,
		const string& effectTrackId = {}) const;
	// 일치하는 배우가 없으면 status를 비워 둔다. 활성 배우를 사용할 수 없거나 하나로 식별할 수 없으면 실패를 반환한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreview 내부 호출 객체
	bool_t Try_GetPresentationBossAnchor(
		const string& archetype, const string& bone, PLAYER_ANCHOR& out, string& status) const;
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Resolve_OccurrenceWorldPivot (instanceId에 world->strSequenceInstanceId 전달)
	bool_t Try_GetSequencePivot(
		const string& instanceId,
		float4x4_t& out,
		uint32_t emissionIndex = 0u,
		const string& bone = {},
		bool_t boneRotation = false,
		const string& effectTrackId = {}) const;
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CutsceneActorSection
	string Get_ObjectSampleStatus(const string& instanceId) const;
	// 오브젝트 소유자는 승인된 시퀀스다. 호출부는 현재 보이는 자세만 조회한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Collect_VisibleObjects(vector<shared_ptr<CWorldSequenceObject>>& out) const;
	// ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Pick_WorldInspection에서 지역 선언에 쓰는 형식이다.
	struct OBJECT_INSPECTION_SAMPLE final
	{
		string instanceId, slotId, objectId, modelAssetId;
		uint32_t emissionIndex = 0u;
		shared_ptr<CWorldSequenceObject> object;
	};
	// 이미 샘플한 복제본을 추가한다. 저작 설정으로 숨긴 오브젝트와 마지막 자세를 유지 중인
	// 오브젝트도 포함한다. 식별 정보 조회는 재생 시간을 진행시키거나 대체 모델을 생성하지 않는다.
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World
	void Collect_ObjectInspectionSamples(vector<OBJECT_INSPECTION_SAMPLE>& out) const;
	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects에서 지역 선언에 쓰고, Sample_ObjectCollider에서 매개변수로 받는다.
	struct OBJECT_COLLIDER_SAMPLE
	{
		string instanceId, colliderTrackId, behavior;
		string shape = "BOX";
		uint32_t emissionIndex = 0;
		float3_t center{}, halfExtents{}, gripPosition{};
		f32_t yawDegrees = 0.f;
		bool_t hasGrip = false;
	};
	// 마지막으로 성공한 Apply_Objects 결과만 읽는다. 조회 과정에서 시계를 진행하거나 재구성하지 않는다.
	// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_DrawBingoHammerColliders
	// 출력 out의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	void Collect_ObjectColliderSamples(vector<OBJECT_COLLIDER_SAMPLE>& out) const;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::~CLevel_ValtanArena
	void Clear();

	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	// 월드 시퀀스 문서에 Area ID가 설정돼 있는지를 플레이어의 준비 상태로 반환한다.
	bool_t Is_Ready() const noexcept
	{
		return !m_Document.Get_AreaId().empty();
	}
	// 소유 객체의 m_Document에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClassSelectionPresentation::Get_Timeline(ClassSelectionPresentation.cpp)
	const CWorldSequenceDocument& Get_Document() const noexcept
	{
		return m_Document;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClassSelectionPresentation::Initialize(ClassSelectionPresentation.cpp)
	const string& Get_Status() const noexcept
	{
		return m_Status;
	}

	/* 저작 인스턴스 하나를 시작한다. 이미 재생 중인 인스턴스를 다시
	   시작하면 최초 시작 시 기록한 기준 자세로 되감는다. */
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Ensure_ShotCutsceneClock
	bool_t Play(
		const string& instanceId,
		const TARGET_SET& targets,
		f32_t playbackSpeed = 1.f,
		const float3_t& positionOffset = {},
		uint32_t durationMs = 0u,
		const optional<OBJECT_PLACEMENT>& placement = {});
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview (instanceId에 world->strSequenceInstanceId 전달)
	bool_t Validate_ObjectPlacement(
		const string& instanceId, const optional<OBJECT_PLACEMENT>& placement, string& status) const;
	// 현재 시각에 기존 오브젝트를 갱신한다. 편집값이 유효하지 않으면 자세와 움직임을 보존한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_BingoBombs
	bool_t Set_ObjectPlacement(
		const string& instanceId, const optional<OBJECT_PLACEMENT>& placement, const TARGET_SET& targets);
	// 서버 결과에 따라 기존 오브젝트의 움직임을 바꾼다. 배치와 CModel은 그대로 사용한다.
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (targetInstanceId에 target->sequenceId 전달)
	bool_t Apply_ObjectMotion(
		const string& targetInstanceId, const string& motionInstanceId, const TARGET_SET& targets);
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Ensure_ShotCutsceneClock (instanceId에 shot.sequenceInstanceId 전달)
	bool_t Is_Playing(const string& instanceId) const;
	/* 레벨이 모든 인스턴스의 제어에서 회수한 배치다. 터진
	   마리오 공은 레벨이 배치 제어를 돌려줄 때까지 시퀀스 샘플에
	   관계없이 숨긴다. */
	// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Update_MarioBallPresentation
	void Set_PlacementSuppressed(uint64_t placementId, bool_t suppressed);
	// m_SuppressedPlacements.contains에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_PlacementSuppressed(uint64_t placementId) const;
	/* 현재 재생 중이거나 마지막 자세를 유지 중인 인스턴스가 제어하는 배치 집합이다.
	   순서 독립적인 서명(없으면 0)으로 복사 없이 변경을 감지한다. pOut을
	   주면 ID를 채우고 null이면 메모리를 할당하지 않는다. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Apply_CinematicSurroundings
	uint64_t Collect_OwnedPlacements(unordered_set<uint64_t>* pOut) const;
	/* 카메라 큐는 컷신 시계를 단독 소유하는
	   플레이어의 읽기 전용 샘플을 사용한다.
	   false면 인스턴스가 재생 중이지 않으므로
	   이전 값으로 카메라를 갱신하지 않는다. */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraShotSection (instanceId에 shot.sequenceInstanceId 전달)
	bool_t Try_GetElapsedMs(const string& instanceId, f32_t& outElapsedMs) const;
	/* 실제 배치에 마지막으로 성공한 자세만 반환한다. 저작
	   레코드는 다시 재생할 때의 기준 자세로 유지한다. */
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Try_GetSequencePivot
	bool_t Try_GetSampledPlacementRecord(
		const string& instanceId, uint64_t placementId, MAP_PLACEMENT_RECORD& outRecord) const;
	/* 편집기는 컷신을 한 프레임에 고정하거나 임의 시점으로 탐색할
	   수 있다. 일시정지 중에는 기준 자세를 보존하고 시간을 진행하지
	   않아 탐색할 때 시퀀스를 다시 시작할 필요가 없다. */
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_CardMiroMarch
	void Set_Paused(bool_t paused);
	// 외부 탐색으로 원본 밀리초를 제공하는 표현 소유자가 사용한다. 프레임
	// 지연이나 진행 연기 뒤에는 재생 음높이와 미디어 위치를 함께 맞춘다.
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Start_Phase
	void Set_ExternalSoundClockRate(f32_t rate);
	// 무비 오디오는 시간 배율의 영향을 받지 않는 별도 경과 시간을 쓴다. 시각 트랙에서는
	// 큐의 시작점만 가져오며 WAV의 경과 시간과 길이는 카메라 슬로모션의 영향을 받지 않는다.
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Start_Phase
	void Set_ExternalSoundTime(f32_t elapsedMs, function<f32_t(f32_t)> sourceToSoundMs);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Update
	void Update_SoundTails(f32_t timeDelta);
	// 화면 표현 소유권은 유지한 채 오디오를 종료한다. 명시적 탐색으로 해당 구간을 다시 재생할 수 있다.
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::On_PhasePlaybackEnd
	void Finish_Sounds();
	// 소리가 들릴 범위는 레벨이 결정한다. 들리지 않는 동안에도 화면 표현 시계는 진행한다.
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	void Set_SoundAudience(function<bool(const string&)> audience);
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Update_EditorCutscene
	void Retire_InstanceSoundTails(const string& instanceId);
	// 현재 m_bPaused 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Paused() const noexcept
	{
		return m_bPaused;
	}
	/* 재생 중인 모든 인스턴스를 같은 실제 경과 시점에서 샘플한다. 연속 진행하는 외부 시계는
	   discontinuous=false를 넘겨 느린 프레임에도 오디오를 유지한다. 뒤로 이동하거나
	   명시적으로 탐색할 때만 오디오를 다시 시작하며 명시적 탐색의 기본값은 true다. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences (elapsedMs에 value.clockMs 전달)
	bool_t Seek_AllToMs(f32_t elapsedMs, const TARGET_SET& targets, bool_t discontinuous = true);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue
	bool_t Seek_InstanceToMs(
		const string& instanceId, f32_t elapsedMs, const TARGET_SET& targets, bool_t discontinuous = true);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	void Stop_Instance(
		const string& instanceId,
		const TARGET_SET& targets,
		bool_t restorePlacements,
		bool_t preserveSoundTail = false);
	/* 재생 중인 인스턴스에서 가장 긴 저작 구간을 반환한다. 도구는 이
	   값으로 탐색 막대의 범위를 정한다. */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraShotSection
	f32_t Get_LongestElapsedSpanMs() const;
	// 명시한 길이는 새 오브젝트 이펙트를 생성할 수 있는 시각을 제한한다. 이미 승인된 이펙트의 잔여 재생은 그 뒤에도 마무리한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview (instanceId에 world->strSequenceInstanceId 전달)
	f32_t Get_InstanceElapsedSpanMs(
		const string& instanceId, f32_t playbackSpeed = 1.f, uint32_t durationMs = 0u) const;

	/* 중지할 때 애니메이션이 제어하던 모든 Deploy 대상을 반환한다. 미리보기가
	   제어를 계속 쥐면 오브젝트 상태를 설정할 수 없어 다음 재생에서 원래
	   상태를 복구하지 못한다. */
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop
	void Stop_All(const TARGET_SET& targets, bool_t restorePlacements = false, bool_t preserveSoundTail = false);

	/* 재생 중인 인스턴스의 시계를 진행시키고 샘플한 표현을 적용한다.
	   대상이 사라지면 그 대상의 인스턴스만 중지한다. */
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Update_CutsceneArenaRise
	void Update(f32_t timeDelta, const TARGET_SET& targets);

	// 리소스 시청의 공통 이동 원점만 구한다. 실제 Object sampler로 첫 방출 pose를
	// 읽으며 모델 생성, 배치 저장, 재생 상태 변경 없이 실패 시 outPosition을 보존한다.
	// 대표 호출 위치 · SequencerPreviewWorld.cpp의 SequencerPreview::Begin_KoukuWorldPreview (instanceId에 def->strSequenceInstanceId 전달)
	static bool_t Try_GetObjectPreviewOrigin(
		const CWorldSequenceDocument& document, const string& instanceId, float3_t& outPosition, string& status);

	/* 제품 플레이어와 Map Tool이 공유하는 시퀀스 평가 함수다. */
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_KeyEditor (반환값을 added에 저장)
	static WORLD_SEQUENCE_TRANSFORM_KEY Sample_Track(
		const WORLD_SEQUENCE_TEMPLATE& sequence, const WORLD_SEQUENCE_TRACK& track, f32_t timeMs);
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance (baseline에 baseline->record 전달)
	static MAP_PLACEMENT_RECORD Compose_SampledRecord(
		const MAP_PLACEMENT_RECORD& baseline, bool_t baselineRuntimeVisible, const WORLD_SEQUENCE_TRANSFORM_KEY& key);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	static const WORLD_SEQUENCE_TRACK* Find_Track(const WORLD_SEQUENCE_TEMPLATE& sequence, const string& slotId);
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	static const WORLD_SEQUENCE_ANIMATION_TRACK* Find_AnimationTrack(
		const WORLD_SEQUENCE_TEMPLATE& sequence, const string& slotId);
	/* 현재 시각에 슬롯이 재생할 클립과 그 클립 구간의 종료 시각을
	   구한다. 트랙 하나인 슬롯은 해당 트랙과 시퀀스 전체 길이를
	   반환해 클립 하나와 체인을 같은 방식으로 조회할 수 있다. */
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects (반환값을 animation에 저장)
	static const WORLD_SEQUENCE_ANIMATION_TRACK* Find_AnimationTrackAt(
		const WORLD_SEQUENCE_TEMPLATE& sequence, const string& slotId, f32_t localMs, f32_t& outWindowEndMs);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_StopCompositionWorldPreview (placementId에 row->first 전달)
	static MAP_RUNTIME_PLACED_ENTRY* Find_Placement(vector<MAP_RUNTIME_PLACED_ENTRY>& placements, uint64_t placementId);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	static bool_t Try_ParseTargetId(const WORLD_SEQUENCE_BINDING& binding, uint64_t& outTargetId);
	/* 합성한 배치 레코드 하나를 실제 표현에 반영한다. 모델 캐시는
	   호출부가 소유해 정적 배치 항목은 매 프레임이 아니라
	   에셋당 한 번 복제한다. */
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Stop_Instance
	static bool_t Apply_RuntimeRecord(
		const TARGET_SET& targets,
		unordered_map<string, shared_ptr<CModel>>& modelCache,
		MAP_RUNTIME_PLACED_ENTRY& entry,
		const MAP_PLACEMENT_RECORD& record);

private:
	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects에서 참조하는 자료형이다.
	struct PREPARED_OBJECT_POOL
	{
		bool acceptsReturns = true;
		uint32_t levelIndex = ETOUI(LEVEL::END);
		uint32_t capacity = 0u;
		vector<shared_ptr<CWorldSequenceObject>> idle;
	};
	// CWorldSequencePlayer::ACTIVE_INSTANCE가 objects의 원소로 보관한다. 한 원소에는 slotId, entityId 값이 함께 들어간다.
	struct OBJECT_INSTANCE
	{
		string slotId;
		uint64_t entityId = 0;
		uint32_t emissionIndex = 0;
		uint32_t levelIndex = ETOUI(LEVEL::END);
		shared_ptr<CWorldSequenceObject> object;
		shared_ptr<PREPARED_OBJECT_POOL> preparationPool;
		shared_ptr<const SAYDON_WEAPON_REPLACEMENT> weaponReplacement;
		shared_ptr<const SAYDON_HAT_REPLACEMENT> hatReplacement;
		shared_ptr<const void> npcPreviewSuppression;
	};
	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Prepare_ObjectResources에서 지역 선언에 쓰고, CWorldSequencePlayer::Remember_SharedObjectModel에서 매개변수로 받는다.
	struct OBJECT_MODEL
	{
		shared_ptr<CModel> model;
		ComPtr<ID3D11ShaderResourceView> diffuse;
		ID3D11Device* deviceIdentity = nullptr;
		ID3D11DeviceContext* contextIdentity = nullptr;
		const CMapAssetCatalog* catalogIdentity = nullptr;
		// 이 몸체와 함께 그릴 제품 보스 표현이다. 비어 있으면 단일 모델을 사용한다.
		string presentationBossArchetypeId;
	};
	// CWorldSequencePlayer::ACTIVE_INSTANCE가 sounds의 원소로 보관한다. 한 원소에는 key, handle 값이 함께 들어간다.
	struct SOUND_INSTANCE
	{
		string key;
		uint64_t handle = 0u;
		f32_t endElapsedMs = 0.f;
		uint32_t mediaDurationMs = 0u;
		uint64_t mediaCycle = 0u;
		bool_t loopToDuration = false;
	};
	// 시퀀스에서 재생을 마무리하는 음향의 소유자 ID·핸들과 남은 시간(밀리초)을 함께 보관한다.
	struct RETIRED_SOUND
	{
		string ownerId;
		uint64_t handle = 0u;
		f32_t remainingMs = 0.f;
	};
	// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play에서 지역 선언에 쓰고, WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Sounds에서 매개변수로 받는다.
	struct ACTIVE_INSTANCE final
	{
		string instanceId;
		string motionInstanceId;
		f32_t motionStartMs = 0.f;
		f32_t elapsedMs = 0.f;
		f32_t playbackSpeed = 1.f;
		float3_t positionOffset{};
		optional<OBJECT_PLACEMENT> placement;
		vector<PLACEMENT_BASELINE> placementBaselines;
		unordered_map<uint64_t, MAP_PLACEMENT_RECORD> sampledPlacements;
		unordered_map<uint64_t, float4x4_t> sampledDeployPivots;
		vector<uint64_t> deployTargets;
		uint32_t durationMs = 0;
		string objectSampleStatus;
		string sampledSubtitleTemplateId;
		f32_t sampledSubtitleLocalMs = 0.f;
		bool_t hasSubtitleSample = false;

		vector<OBJECT_INSTANCE> objects;
		vector<OBJECT_COLLIDER_SAMPLE> objectColliderSamples;
		// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Commit_EffectPreviews 내부 호출 객체의 매개변수 형식으로 쓰인다.
		struct EFFECT_INSTANCE
		{
			string key;
			uint32_t handle = 0;
			uint64_t v1Handle = 0;
			shared_ptr<const EFFECT_DOCUMENT_DESC> sourceDocument;
			optional<OBJECT_PLACEMENT> sampledPlacement;
			float3_t sampledPositionOffset{};
			string effectTrackId;
		};
		vector<EFFECT_INSTANCE> effects;
		vector<SOUND_INSTANCE> sounds;
		bool_t seekSounds = false;
		// 명시적 scrub만 즉시 exact sample을 제출한다. 정상 외부 clock은 Service의 catch-up을 사용한다.
		bool_t exactEffectSample = false;
		bool_t soundPlaybackFinished = false;
		unordered_map<string, PLAYER_ANCHOR> emissionAnchors;
	};

	/* 정상 종료한 시퀀스는 저작 마지막 프레임을 유지한다. 오류로
	   중단한 경우에만 이 경로에서 대상을 반환한다. 완료 즉시 반환하면
	   펼친 다리가 시작 프레임의 접힌 자세로 튄다. */
	enum class APPLY_RESULT
	{
		PLAYING,
		FINISHED,
		FAILED,
	};
	// 단건·전체 탐색에 같은 이전 시각을 적용한다. 실패 시 해당 인스턴스를 종료할지는 호출자가 정한다.
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Seek_AllToMs
	APPLY_RESULT Seek_ActiveInstance(
		ACTIVE_INSTANCE& active, f32_t elapsedMs, const TARGET_SET& targets, bool_t discontinuous);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Update
	APPLY_RESULT Apply_Instance(ACTIVE_INSTANCE& active, const TARGET_SET& targets);
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_ObjectMotionChain
	bool_t Prepare_ObjectResources(const WORLD_SEQUENCE_INSTANCE& instance, const TARGET_SET& targets);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	bool_t Prepare_ObjectMotionChain(const WORLD_SEQUENCE_INSTANCE& instance, const TARGET_SET& targets);
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	bool_t Apply_Objects(
		ACTIVE_INSTANCE& active,
		const WORLD_SEQUENCE_INSTANCE& instance,
		const WORLD_SEQUENCE_TEMPLATE& sequence,
		const TARGET_SET& targets,
		f32_t localMs,
		bool_t visible,
		bool_t holdFinalPose = false,
		f32_t emissionStartMs = 0.f,
		f32_t emissionRate = 1.f,
		const string& emissionMotionId = {});
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects
	bool_t Get_EmissionAnchor(
		ACTIVE_INSTANCE& active,
		const TARGET_SET& targets,
		const string& key,
		f32_t birthMs,
		const PLAYER_ANCHOR& baseline,
		PLAYER_ANCHOR& out);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects (postTransform에 targets.objectWorldPostTransform 전달)
	static bool_t Sample_ObjectWorld(
		const ACTIVE_INSTANCE& active,
		const WORLD_SEQUENCE_INSTANCE& instance,
		const WORLD_SEQUENCE_TEMPLATE& sequence,
		const WORLD_SEQUENCE_OBJECT_RESOURCE& resource,
		const string& slotId,
		const PLAYER_ANCHOR& anchor,
		uint32_t emitter,
		f32_t ageMs,
		float4x4_t& out,
		string& status,
		bool_t inheritObjectRotation = true,
		const TARGET_SET::POST_TRANSFORM& postTransform = {});
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	bool_t Apply_ObjectEffects(
		ACTIVE_INSTANCE& active, const WORLD_SEQUENCE_INSTANCE& instance, const TARGET_SET& targets);
	struct EFFECT_TRANSFORM_PROVIDER;
	bool_t Sample_EffectChain(
		ACTIVE_INSTANCE& active,
		const TARGET_SET& targets,
		const vector<PLAYER_ANCHOR>& anchors,
		unordered_set<string>& wanted,
		bool_t exactEffectSample,
		const string& firstId,
		f32_t firstStartMs,
		f32_t cutoffMs);
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	void Apply_Sounds(ACTIVE_INSTANCE& active);
	f32_t Get_SoundBirthTime(f32_t start, uint32_t rowStart, uint64_t epoch, f32_t period, f32_t rate) const;
	void Sample_SoundChain(
		ACTIVE_INSTANCE& active,
		unordered_set<string>& wanted,
		f32_t soundElapsedMs,
		const string& firstId,
		f32_t firstStartMs,
		f32_t cutoffMs);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Update
	void Retire_Sounds(ACTIVE_INSTANCE& active);
	void Stop_RetiredSounds(const string& ownerId = {});
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Clear
	void Release_Objects(ACTIVE_INSTANCE& active);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Clear
	void Clear_PreparedObjects();
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Prewarm_ObjectInstances
	bool_t Prewarm_ObjectInstancesInternal(
		const string& instanceId, uint32_t copies, const TARGET_SET& targets, uint32_t maximumNewCopies, bool_t& ready);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Remember_SharedObjectModel
	static bool_t Same_ObjectModelInputs(
		const WORLD_SEQUENCE_OBJECT_RESOURCE& left, const WORLD_SEQUENCE_OBJECT_RESOURCE& right);
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Prepare_ObjectResources
	bool_t Admit_PresentationBossModel(
		const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const TARGET_SET& targets, OBJECT_MODEL& out);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Find_SharedObjectModel
	bool Matches_PreparedModel(
		const string& objectId,
		const OBJECT_MODEL& model,
		const WORLD_SEQUENCE_OBJECT_RESOURCE& resource,
		const TARGET_SET& targets) const;
	const OBJECT_MODEL* Find_PreparedObjectModel(
		const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const TARGET_SET& targets) const;
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects (반환값을 prepared에 저장)
	const OBJECT_MODEL* Find_SharedObjectModel(
		const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const TARGET_SET& targets) const;
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Prepare_ObjectResources (model에 model->second 전달)
	void Remember_SharedObjectModel(
		const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const OBJECT_MODEL& model, const TARGET_SET& targets) const;
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	void Release_DeployPreviews(const ACTIVE_INSTANCE& active, const TARGET_SET& targets);

private:
	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Preview_EffectDocument에서 지역 선언에 쓰는 형식이다.
	struct EFFECT_PREVIEW final
	{
		shared_ptr<const EFFECT_DOCUMENT_DESC> document;
		shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> target;
		f32_t durationSeconds = 0.f;
	};
	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Preview_EffectSelection에서 지역 선언에 쓰는 형식이다.
	struct EFFECT_SELECTION final
	{
		string assetId, effectTrackId;
		shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> target;
	};
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Clear_EffectPreviews
	static shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> Find_PreviewTarget(
		const unordered_map<string, EFFECT_PREVIEW>& source,
		const optional<EFFECT_SELECTION>& filter,
		const ACTIVE_INSTANCE::EFFECT_INSTANCE& effect);
	bool Commit_EffectPreviews(
		unordered_map<string, EFFECT_PREVIEW> previews, optional<EFFECT_SELECTION> selection, string& status);

	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Prepare_PlaybackSubset에서 지역 선언에 쓰는 형식이다.
	struct PREPARED_PLAYBACK_SUBSET final
	{
		shared_ptr<const CWorldSequenceDocument> document;
		uint32_t levelIndex = {};
		ID3D11Device* deviceIdentity = nullptr;
		ID3D11DeviceContext* contextIdentity = nullptr;
		const CMapAssetCatalog* catalogIdentity = nullptr;
	};
	CWorldSequenceDocument m_Document;
	unordered_map<string, PREPARED_PLAYBACK_SUBSET> m_PreparedPlaybackSubsets;
	unordered_map<string, EFFECT_PREVIEW> m_EffectPreviews;
	optional<EFFECT_SELECTION> m_EffectSelection;
	bool_t m_bPaused = false;
	vector<ACTIVE_INSTANCE> m_Active;
	vector<RETIRED_SOUND> m_RetiredSounds;
	f32_t m_ExternalSoundClockRate = 1.f;
	bool_t m_HasExternalSoundClock = false;
	f32_t m_ExternalSoundElapsedMs = 0.f;
	function<f32_t(f32_t)> m_SourceToSoundTime;
	function<bool(const string&)> m_SoundAudience;
	// 종료한 시계는 더 진행하지 않는다. 명시적으로 중지하거나 재생을 다시 시작할 때까지 마지막 자세를 소유한다.
	vector<ACTIVE_INSTANCE> m_Held;
	unordered_map<string, shared_ptr<CModel>> m_ModelCache;
	unordered_map<string, OBJECT_MODEL> m_ObjectModels;
	unordered_map<string, shared_ptr<PREPARED_OBJECT_POOL>> m_PreparedObjectPools;
	unordered_map<string, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>> m_EffectSnapshots;
	unordered_set<uint64_t> m_SuppressedPlacements;
	string m_Status;

};

NS_END
