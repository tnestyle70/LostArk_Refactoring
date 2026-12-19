#pragma once

#include "Client_StdDefines.h"

// 캐릭터 선택 Movie의 장면·트랙·재생 상태와 편집·이력·저장·게시·검사 계약을 선언한다.

#include "MovieDataFormat.h"
#include "EffectRecoveryCamera.h"
#include "ClassSelectionTimeline.h"
#include "ClassMovieInspection.h"
#include "EditorUndoHistory.h"
#include "WorldSequencePlayer.h"
#include "Effect_Presentation.h"

NS_BEGIN(Client)

class CCamera_Free;
class CClassSelectionLightFrame;

// 직업 선택 연출의 시계는 이 객체가 소유한다. 플레이어는 복제 계층이 소유하고,
// 모델은 WorldSequence, 파티클은 기존 월드 루트 Effect 서비스로 표현한다.
class CClassSelectionPresentation final
{
public:
	// 기존 호출자도 파서와 동일한 장면·트랙 값을 사용한다.
	using CLOCK_KEY = MovieData::CLOCK_KEY;
	using MATERIAL_KEY = MovieData::MATERIAL_KEY;
	using MATERIAL_CURVE = MovieData::MATERIAL_CURVE;
	using MATERIAL_TRACK = MovieData::MATERIAL_TRACK;
	using LIGHT_KEY = MovieData::LIGHT_KEY;
	using LIGHT_TRACK = MovieData::LIGHT_TRACK;
	using EFFECT_ROOT_KEY = MovieData::EFFECT_ROOT_KEY;
	using EFFECT_PARAMETER_KEY = MovieData::EFFECT_PARAMETER_KEY;
	using EFFECT_PARAMETER_TRACK = MovieData::EFFECT_PARAMETER_TRACK;
	using EFFECT_TRACK = MovieData::EFFECT_TRACK;
	using PHASE = MovieData::PHASE;
	using SCENE = MovieData::SCENE;

public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CClassSelectionPresentation& operator=(const CClassSelectionPresentation&) = delete;
	// CClassSelectionPresentation의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CClassSelectionPresentation() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CClassSelectionPresentation(const CClassSelectionPresentation&) = delete;
	~CClassSelectionPresentation();

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Play_ClassCinematic
	bool Play(const string& classId);
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Fail
	void Stop();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::~CLevel_CharacterSelect
	void Clear();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ShowcasePresentation
	void Update(float deltaSeconds);
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Start_Phase
	void Set_Paused(bool paused);
	// 검사용 자유 카메라로 전환해도 무비 시간은 계속 흐르고 액터와 이펙트 핸들도 계속 갱신된다.
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World
	bool Set_InspectionFreeCamera(bool free, string& status);
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection
	// 현재 m_InspectionFreeCamera 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_InspectionFreeCamera() const
	{
		return m_InspectionFreeCamera;
	}
	// false는 Timeline에 필요한 stable ID/label/선택·표시 flags만 투영한다. 원본 owner와 시계는 공유한다.
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World (반환값을 state에 저장)
	CLASS_MOVIE_INSPECTION_STATE Get_WorldInspection(
		const string& classId, bool loop, bool includeRuntimeDetails = true) const;
	// 대표 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Open_ClassMovieBackground
	CLASS_MOVIE_INSPECTION_SELECTION Get_WorldInspectionSelection(const string& classId, bool loop) const;
	// 대표 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Open_ClassMovieBackground
	bool Inspect_World(const string& classId, bool loop, const CLASS_MOVIE_INSPECTION_COMMAND& command, string& status);
	// 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Update_InspectionPicking
	bool Pick_WorldInspection(const float3_t& origin, const float3_t& direction, string& status);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ShowcasePresentation
	void Update_InspectionPicking(bool productPointerHovered);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	// 현재 m_InspectionPickArmed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_InspectionPickArmed() const
	{
		return m_InspectionPickArmed;
	}
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Can_ChangeRuntimeStructure
	bool Is_InspectionBackgroundVisible() const;
	// 대표 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다 (반환값을 sampled에 저장)
	bool Seek(const string& classId, bool loop, double wallMs);
	// 대표 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool Set_PlaybackRate(double rate);
	// 대표 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	// 이 객체에 저장된 m_PlaybackRate 값을 반환한다.
	double Get_PlaybackRate() const
	{
		return m_PlaybackRate;
	}
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection
	double Get_SourceClockMs() const;
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	double Get_SourceRate() const;
	// 소유 객체의 m_CameraSample에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const CLASS_MOVIE_CAMERA_SAMPLE& Get_CameraSample() const
	{
		return m_CameraSample;
	}
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Edit_AuthoringTiming (반환값을 timeline에 저장)
	shared_ptr<const CLASS_MOVIE_TIMELINE> Get_Timeline(const string& classId, bool loop) const;
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Edit_AuthoringTiming (반환값을 movieStart에 저장)
	double Map_TimelineTime(const string& classId, bool loop, double timeMs, bool toSource) const;
	// 이 인스턴스의 V1 편집 초안은 Play·Stop·Seek와 단계 전환을 거쳐도 유지한다.
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool Preview_EffectDocument(
		const EFFECT_DOCUMENT_DESC& document, string& status, const vector<string>* drawElementIds = nullptr);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool Clear_EffectPreviews(string& status);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Play_ClassCinematicSelection
	bool Play_EffectSelection(
		const string& classId,
		bool loop,
		const EFFECT_DOCUMENT_DESC& full,
		const EFFECT_DOCUMENT_DESC& selected,
		const vector<string>& drawElementIds,
		double startAgeMs,
		double endAgeMs,
		bool repeat,
		string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool Preview_EffectSelection(
		const EFFECT_DOCUMENT_DESC& full,
		const EFFECT_DOCUMENT_DESC& selected,
		const vector<string>& drawElementIds,
		double startAgeMs,
		double endAgeMs,
		string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	// m_Selection.has_value에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Is_SelectionActive() const
	{
		return m_Selection.has_value();
	}
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	// 현재 캐릭터 선택 연출이 구간 제한이 있는 반복 재생으로 설정되었는지 확인한다.
	bool Is_SelectionRepeating() const
	{
		return m_Selection && m_Selection->bounded && m_Selection->repeat;
	}

	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Save_Authoring
	bool Begin_Authoring(string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	// staged의 값을 출력 참조 out로 옮긴다.
	bool Get_AuthoringBox(
		const string& classId,
		bool loop,
		const string& kind,
		const string& boxId,
		CLASS_MOVIE_AUTHORING_BOX& out,
		string& status);
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Edit_AuthoringTiming
	bool Apply_AuthoringBox(
		const CLASS_MOVIE_AUTHORING_BOX& before, const DATA_JSON_VALUE& replacement, string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다 (classId에 state.selectedClassId 전달)
	bool Get_RepeatMovie(const string& classId) const;
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	bool Set_RepeatMovie(const string& classId, bool repeat, string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	// 현재 m_CompletedHold 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_CompletedHold() const
	{
		return m_CompletedHold;
	}
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World
	bool Save_Authoring(string& status, bool publish = true);
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Save_Authoring
	bool Publish_Authoring(string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	bool Edit_AuthoringTiming(
		const CLASS_MOVIE_AUTHORING_BOX& before,
		double sourceStartMs,
		double sourceEndMs,
		CLASS_MOVIE_TIMING_EDIT gesture,
		string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	void Set_AuthoringHistorySelection(const CLASS_MOVIE_HISTORY_SELECTION& selection);
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Undo_Authoring
	void Finish_AuthoringHistory();
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	bool Can_UndoAuthoring() const;
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	bool Can_RedoAuthoring() const;
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	bool Undo_Authoring(CLASS_MOVIE_HISTORY_SELECTION& restored, string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	bool Redo_Authoring(CLASS_MOVIE_HISTORY_SELECTION& restored, string& status);
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World
	bool Reload_Authoring(string& status);
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection
	// 직업 선택 연출 저작 상태가 존재하고 미저장 변경 표시가 켜졌는지 확인한다.
	bool Has_AuthoringChanges() const
	{
		return m_Authoring && m_Authoring->dirty;
	}
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	// m_Authoring 조건을 만족하는 경우 m_Authoring->generation를 반환한다. 그 밖에는 0u를 반환한다.
	uint64_t Get_AuthoringGeneration() const
	{
		return m_Authoring ? m_Authoring->generation : 0u;
	}
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Save_Authoring
	// 직업 선택 연출의 저작 게시 작업이 대기 중인지 조회한다.
	bool Is_AuthoringPublishPending() const
	{
		return m_Authoring && m_Authoring->publishProcess;
	}
	// 저작 세션이 있으면 그 세션의 상태 문구를, 없으면 일반 캐릭터 선택 표현 상태를 빌려준다.
	const string& Get_AuthoringStatus() const
	{
		return m_Authoring ? m_Authoring->status : m_Status;
	}
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render_ClassSelectMovieControls
	// 현재 m_Paused 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Paused() const
	{
		return m_Paused;
	}
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	// 이 객체에 저장된 m_LoopCycle 값을 반환한다.
	uint64_t Get_LoopCycle() const
	{
		return m_LoopCycle;
	}
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	// 이 객체에 저장된 m_PlaybackToken 값을 반환한다.
	uint64_t Get_PlaybackToken() const
	{
		return m_PlaybackToken;
	}
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render_ClassSelectMovieControls
	// 이 객체에 저장된 m_ElapsedMs(밀리초) 값을 반환한다.
	double Get_ClockMs() const
	{
		return m_ElapsedMs;
	}
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render_ClassSelectMovieControls
	double Get_DurationMs() const;
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다 (classId에 state.selectedClassId 전달)
	double Get_PhaseDurationMs(const string& classId, bool loop) const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	// m_Active 값이 nullptr와 다른지 확인한다.
	bool Is_Active() const
	{
		return m_Active != nullptr;
	}
	// 대표 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Open_ClassMovieBackground
	// Is_Active(), m_Looping가 참일 때만 true다.
	bool Is_Looping() const
	{
		return Is_Active() && m_Looping;
	}
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World
	bool Has_Class(const string& classId) const;
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_CharacterSelect::Get_ClassCinematicStatus(Level_CharacterSelect.h)
	const string& Get_Status() const
	{
		return m_Status;
	}
	const string& Get_ActiveClass() const;
	const string& Get_BackgroundAreaId(const string& classId) const;

	// UI 없는 계약 검사도 같은 파서를 사용한다. 파싱에 실패하면 out의 기존 값을 보존한다.
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 LoadScenes
	// staged의 값을 출력 참조 out로 옮긴다.
	static bool Parse(const DATA_JSON_VALUE& root, const string& areaId, vector<SCENE>& out, string& error);
	// 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation
	static bool Load_EffectTargets(const string& areaId, vector<string>& out, string& error);
	// 장면별 배경이 없으면 레지스트리의 기존 연출 Area를 쓴다. 중복을 제거한
	// Area 목록을 게시하기 전에 manifest 전체를 검증한다.
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_CharacterSelect (areaId에 pEntry->pMapAreaId 전달)
	// staged의 값을 출력 참조 outAreaIds로 옮긴다.
	static bool Load_BackgroundAreas(
		const string& areaId, const string& fallbackAreaId, vector<string>& outAreaIds, string& outStatus);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	static bool Is_Configured();

private:
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Initialize
	static bool Validate_WorldExclusions(
		const vector<SCENE>& scenes, const CWorldSequenceDocument& document, string& status);
	// 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World (excluded에 command.enabled 전달)
	bool Set_WorldExcluded(const string& classId, const string& objectId, bool excluded, string& status);
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Frame
	void Apply_WorldInspection();
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Play_EffectSelection (elapsedMs에 selection.startMs 전달)
	bool Start_Phase(
		const SCENE& scene,
		bool loop,
		double elapsedMs,
		uint64_t loopCycle = 0u,
		bool desiredPaused = false,
		bool rebuildEffects = false);
	// 시계 소유자는 무비다. 선택 구간 끝이 전체 Intro/Loop 끝과 겹치면 선택 구간에서 먼저 처리한다.
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Update
	void Update_InspectionCameraMode();
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Update
	void On_SelectionPlaybackEnd();
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Update
	void On_PhasePlaybackEnd(const PHASE& phase, uint32_t holdSourceEndMs);
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Update
	bool Sample_Frame();
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Frame
	bool Sample_Camera(const PHASE& phase, float sampleMs);
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Frame
	bool Sample_MaterialsAndLights(const PHASE& phase, float sampleMs);
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Frame
	bool Sample_Effects(const PHASE& phase, float sampleMs);
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Stop
	void Stop_Effects();
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Play_EffectSelection (selectedTarget에 selection.target 전달)
	bool Prepare_SelectionTargets(
		const EFFECT_DOCUMENT_DESC& full,
		const EFFECT_DOCUMENT_DESC& selected,
		const vector<string>& drawElementIds,
		shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>& fullTarget,
		shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>& selectedTarget,
		string& status);

	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Update
	void Fail(const string& reason);

	// ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Capture_AuthoringHistory에서 참조하는 자료형이다.
	struct AUTHORING_HISTORY_DOCUMENT final
	{
		// 무비 JSON은 크므로 각 편집 단계에는 DOM 전체 대신 압축된 텍스트를 보관한다.
		string manifest, world;
	};
	// ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Restore_AuthoringHistory에서 selection 값을 읽는다.
	struct AUTHORING_HISTORY_STATE final
	{
		shared_ptr<const AUTHORING_HISTORY_DOCUMENT> document;
		CLASS_MOVIE_HISTORY_SELECTION selection;
	};
	// ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Save_Authoring에서 dirty·document 필드에 값을 기록한다.
	// ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Reload_Authoring에서 generation·manifest 값을 읽는다.
	struct AUTHORING_STATE final
	{
		DATA_JSON_VALUE manifest, world, manifestBase, worldBase;
		uint64_t generation = 1u;
		bool dirty = false, needsPublish = false, appliedToPreview = false;
		vector<SCENE> scenes;
		CWorldSequenceDocument document;
		HANDLE publishProcess = nullptr;
		std::filesystem::path publishLog;
		string status;
		CEditorUndoHistory<AUTHORING_HISTORY_STATE> history{16u};
		shared_ptr<const AUTHORING_HISTORY_DOCUMENT> historyDocument;
		uint64_t historyGeneration = 0u;
		// 객체의 수명이 끝날 때 publishProcess에 CloseHandle 적용으로 획득한 자원을 정리한다.
		~AUTHORING_STATE()
		{
			if (publishProcess)
			{
				CloseHandle(publishProcess);
			}
		}
	};
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Begin_AuthoringHistory
	AUTHORING_HISTORY_STATE Capture_AuthoringHistory();
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Set_RepeatMovie
	void Begin_AuthoringHistory();
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Undo_Authoring 내부 람다
	// selection의 값을 출력 참조 restored로 옮긴다.
	bool Restore_AuthoringHistory(
		const AUTHORING_HISTORY_STATE& target,
		const AUTHORING_HISTORY_STATE& expected,
		CLASS_MOVIE_HISTORY_SELECTION& restored,
		string& status);
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Save_Authoring
	bool Validate_Authoring(
		const DATA_JSON_VALUE& manifest,
		const DATA_JSON_VALUE& world,
		vector<SCENE>& scenes,
		CWorldSequenceDocument& document,
		string& status) const;
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Play
	bool Prepare_Authoring(const vector<SCENE>& scenes, const CWorldSequenceDocument& document, string& status);
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Play
	bool Commit_Authoring(vector<SCENE> scenes, const CWorldSequenceDocument& document, string& status);
	// 대표 호출 위치 · ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Save_Authoring
	void Start_AuthoringPublish();
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Update
	void Poll_AuthoringPublish();
	unique_ptr<AUTHORING_STATE> m_Authoring;
	CLASS_MOVIE_HISTORY_SELECTION m_AuthoringHistorySelection;
	CWorldSequencePlayer m_Resources;
	unique_ptr<CWorldSequencePlayer> m_Active;
	CWorldSequencePlayer::TARGET_SET m_Targets;
	weak_ptr<CCamera_Free> m_Camera;
	shared_ptr<CClassSelectionLightFrame> m_LightFrame;
	vector<SCENE> m_Scenes;
	const SCENE* m_Scene = nullptr;
	double m_ElapsedMs = 0.;
	double m_PlaybackRate = 1.;
	CLASS_MOVIE_CAMERA_SAMPLE m_CameraSample;
	mutable map<pair<string, bool>, shared_ptr<const CLASS_MOVIE_TIMELINE>> m_Timelines;
	mutable map<string, map<string, double>> m_AnimationDurations;
	uint64_t m_LoopCycle = 0u;
	uint64_t m_PlaybackToken = 0u;
	// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Effects에서 assetId·loopCycle 필드에 값을 기록한다.
	struct ACTIVE_EFFECT final
	{
		string assetId;
		EFFECT_WORLD_ROOT_HANDLE handle;
		bool sampledInLoop = false;
		uint64_t loopCycle = 0u;
	};
	map<string, ACTIVE_EFFECT> m_Effects;
	map<string, shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>> m_EffectPreviews;
	// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Play_EffectSelection에서 assetId·classId 필드에 값을 기록한다.
	// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Preview_EffectSelection에서 classId·loop 값을 읽는다.
	struct EFFECT_SELECTION final
	{
		string classId, assetId, occurrenceId;
		bool loop = false, repeat = false, bounded = true;
		double startMs = 0., endMs = 0.;
		shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> target;
	};
	optional<EFFECT_SELECTION> m_Selection;
	bool m_Looping = false;
	bool m_Paused = false;
	bool m_CompletedHold = false;
	bool m_DeferAdvance = false;
	bool m_OwnsCamera = false;
	bool m_InspectionFreeCamera = false;
	string m_InspectionClass, m_InspectionSoloObject, m_InspectionStatus;
	// 같은 objectId의 두 배치를 구별한다. 선택 강조와 Box Detail은 이 인스턴스의 슬롯을 함께 사용한다.
	string m_InspectionSelectedInstance, m_InspectionSelectedSlot;
	set<string> m_InspectionMutedObjects;
	uint32_t m_InspectionPickedMesh = UINT32_MAX;
	uint64_t m_InspectionSelectionGeneration = 0u;
	bool m_InspectionShowBackground = true, m_InspectionShowEffects = true;
	bool m_InspectionPickArmed = false, m_InspectionPickReleased = false;
	string m_Status = "Class selection cinematics are not loaded.";

public:
	// 선택 연출을 준비하지 못해도 서버가 승인한 아레나 입장은 유지한다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize (areaId에 entry->pMapAreaId 전달)
	bool Initialize(
		const string& areaId, const CWorldSequencePlayer::TARGET_SET& targets, const shared_ptr<CCamera_Free>& camera);
};
NS_END
