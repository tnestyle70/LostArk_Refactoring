#pragma once

#include "Client_StdDefines.h"

// 캐릭터 선택 Movie의 표시용 타임라인·편집 박스·선택 이력·카메라 표본 자료형을 정의한다.

#include "DataJson.h"
#include "EffectCameraRow.h"

NS_BEGIN(Client)

// Projection of the admitted movie, refreshed after a validated authoring edit.
// Movie milliseconds include the
// source time-dilation curve; source milliseconds address the original tracks.
// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Get_Timeline에서 camera·id 필드에 값을 기록한다.
// ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Edit_AuthoringTiming에서 playbackRate·sourceClipEndMs 값을 읽는다.
struct CLASS_MOVIE_TIMELINE_BOX final
{
	string id, label, resource;
	double movieStartMs = 0., movieEndMs = 0., sourceStartMs = 0., sourceEndMs = 0.;
	double playbackRate = 1., sourceOffsetMs = 0.;
	double nativeDurationMs = 0., sourceClipEndMs = 0., movieHoldEndMs = 0.;
	bool loopAnimation = false;
	vector<double> keyMovieTimes;
	optional<EFFECT_CAMERA_ROW> camera;
	// Animation과 Material 상세가 현재 인스턴스·슬롯의 모델 TRS 행을 연다. 같은 모델 파일을 쓰는 행도 구별한다.
	string modelTransformBoxId;
};
// Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_GetEffectCinematicTimeline에서 id·kind 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Select_Box에서 id·kind 값을 읽는다.
struct CLASS_MOVIE_TIMELINE_ROW final
{
	string kind, id, label;
	vector<CLASS_MOVIE_TIMELINE_BOX> boxes;
};
// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Get_Timeline에서 classId·loop 필드에 값을 기록한다.
// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Get_Timeline에서 rows 값을 읽는다.
struct CLASS_MOVIE_TIMELINE final
{
	// 타임라인, 장면 피킹, 원본 저작 행이 공유하는 모델 배치 식별자다.
	static string Make_ModelBoxId(const string& instanceId, const string& slotId)
	{
		return instanceId + ".transform." + slotId;
	}

	string classId;
	bool loop = false;
	double movieDurationMs = 0., sourceDurationMs = 0.;
	vector<CLASS_MOVIE_TIMELINE_ROW> rows;
	// 이 스냅샷이 가리키는 Intro 또는 Loop의 설정이다. Box Detail은 편집 중에 별도 사본을 쓴다.
	bool timeControlEnabled = true;
};
// A copied row draft; identities address the source, never a saved vector index.
enum class CLASS_MOVIE_TIMING_EDIT
{
	MOVE,
	TRIM_START,
	TRIM_END
};

// ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Get_AuthoringBox에서 value 필드에 값을 기록한다.
// ClassSelectionPresentation_Authoring.cpp의 CClassSelectionPresentation::Apply_AuthoringBox에서 boxId·classId 값을 읽는다.
struct CLASS_MOVIE_AUTHORING_BOX final
{
	string classId, kind, boxId;
	bool loop = false;
	uint64_t generation = 0u;
	DATA_JSON_VALUE value;
};
// Stable editor selection accompanying an authored change. Playback itself is
// not history: cursorMs is the editor's Movie time, restored without a Play.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Capture_HistorySelection에서 boxId·classId 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Process_HistoryRequest에서 classId·keyId 값을 읽는다.
struct CLASS_MOVIE_HISTORY_SELECTION final
{
	string classId, kind, boxId, keyId;
	bool loop = false;
	double cursorMs = 0.;
};
// CLASS_SELECTION_PREVIEW_STATE가 cameraSample 멤버로 함께 보관하는 상태다. valid, rowId 값은 이 멤버에 속한다.
struct CLASS_MOVIE_CAMERA_SAMPLE final
{
	bool valid = false;
	string rowId;
	double movieMs = 0., sourceMs = 0.;
	float aspect = 1.f;
	VALTAN_CINEMATIC_CAMERA_POSE pose;
	float3_t up{0.f, 1.f, 0.f};
};
NS_END
