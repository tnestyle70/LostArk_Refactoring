#pragma once

#include "DeveloperToolCommands.h"

// Movie 소유자의 월드 오브젝트 상태·선택을 조회하고 검사 명령을 전달하는 자료형과 콜백 계약을 정의한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)
// Read-only projection of the existing Movie owner; no editor owns another clock.
// ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection에서 excluded·id 필드에 값을 기록한다.
// ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection에서 id·meshCount 값을 읽는다.
struct CLASS_MOVIE_WORLD_ITEM final
{
	string id, instanceId, slotId, objectId, label, modelAssetId;
	vector<string> materials;
	float3_t position{};
	bool sampled = false, authoredVisible = false, drawn = false;
	bool selected = false, solo = false, muted = false, excluded = false;
	uint32_t meshCount = 0u;
};

// ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection에서 active·cameraPosition 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_VisibilityControls에서 items·selectedId 값을 읽는다.
struct CLASS_MOVIE_INSPECTION_STATE final
{
	string classId, selectedId, status, backgroundAreaId;
	bool loop = false, active = false, freeCamera = false, pickArmed = false;
	bool showBackground = true, showEffects = true, dirty = false;
	bool canEditBackground = false;
	double movieMs = 0., sourceMs = 0.;
	float3_t cameraPosition{};
	uint32_t pickedMesh = UINT32_MAX;
	// Transient selection event; selecting the same model again is observable.
	uint64_t selectionGeneration = 0u;
	vector<CLASS_MOVIE_WORLD_ITEM> items;
};
// 선택 동기화는 모델 목록·재질 문자열·현재 pose 표본을 요구하지 않는다.
// 매 프레임 호출자는 이 작은 상태만 읽고, 전체 목록은 Inspector가 요청할 때 구성한다.
// ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspectionSelection에서 active·freeCamera 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Sync_WorldSelection에서 selectedId·selectionGeneration 값을 읽는다.
struct CLASS_MOVIE_INSPECTION_SELECTION final
{
	string selectedId;
	uint64_t selectionGeneration = 0u;
	bool active = false, freeCamera = false, pickArmed = false;
};
enum class CLASS_MOVIE_INSPECTION_ACTION
{
	SELECT,
	SOLO,
	MUTE,
	EXCLUDE,
	CLEAR_PREVIEW,
	FREE_CAMERA,
	FOCUS,
	PICK_IN_SCENE,
	BACKGROUND,
	EFFECTS,
	SAVE,
	RELOAD
};
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Submit_Inspection에서 action·enabled 필드에 값을 기록한다.
// ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World에서 action·enabled 값을 읽는다.
struct CLASS_MOVIE_INSPECTION_COMMAND final
{
	CLASS_MOVIE_INSPECTION_ACTION action = CLASS_MOVIE_INSPECTION_ACTION::SELECT;
	string itemId;
	bool enabled = true;
};
// ClassMovieAuthoring.cpp의 CDevTool_Manager::Build_ClassMovieInspectionCallbacks에서 command·pAuthoring 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_Details에서 selection 값을 읽는다.
struct CLASS_MOVIE_INSPECTION_CALLBACKS final
{
	bool Open_Background(const string& classId, const string& areaId, string& status) const
	{
#ifdef _DEBUG
		return pAuthoring && pAuthoring->Open_ClassMovieBackground(classId, areaId, status);
#else
		return false;
#endif
	}
	function<CLASS_MOVIE_INSPECTION_STATE(const string&, bool)> state;
	// Timeline은 최신 선택/표시 flags와 label만 소비한다. pose 표본·mesh 재질 목록은 별도 Inspector가 요청한다.
	// 미연결 소비자는 기존 state를 사용하므로 이전 callback 구성도 동작한다.
	function<CLASS_MOVIE_INSPECTION_STATE(const string&, bool)> timelineState;
	function<CLASS_MOVIE_INSPECTION_SELECTION(const string&, bool)> selection;
	function<bool(const string&, bool, const CLASS_MOVIE_INSPECTION_COMMAND&, string&)> command;
	// MapTool로 넘어가기 직전에 활성 레벨과 배경의 일치 여부를 다시 확인한다.
	ISequencerAuthoringCommands* pAuthoring = nullptr;
};
NS_END
