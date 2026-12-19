#pragma once

#include "DeveloperToolCommands.h"
#include "Client_StdDefines.h"

// 캐릭터 선택 Movie 세션과 현재 Level을 잇는 편집·재생 계약이다. 세션이 callback을 소유하며
// 재생기·편집 초안과 카메라는 현재 Level이 소유한다. snapshot은 UI 프레임에 값으로 전달한다.
#include "ClassMovieInspection.h"
#include "ClassSelectionTimeline.h"

NS_BEGIN(Client)

class ICompositionWorkbenchSession;

// CLASS_SELECTION_PREVIEW_STATE가 options의 원소로 보관한다. 한 원소에는 categoryId 값이 함께 들어간다.
struct CLASS_SELECTION_PREVIEW_OPTION final
{
	string categoryId, label, classId;
};

// ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks에서 active·activeClassId 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_Details에서 active·activeClassId 값을 읽는다.
struct CLASS_SELECTION_PREVIEW_STATE final
{
	vector<CLASS_SELECTION_PREVIEW_OPTION> options;
	size_t selectedCategory = 0u;
	string selectedClassId, activeClassId, selectedLabel;
	bool authoringDirty = false, authoringPublishPending = false;
	bool canUndoAuthoring = false, canRedoAuthoring = false;
	string authoringStatus;
	uint64_t authoringGeneration = 0;
	bool available = false;
	bool active = false;
	bool paused = false;
	bool looping = false;
	bool repeatMovie = true;
	bool completedHold = false;
	uint64_t ownerToken = 0;
	uint64_t loopCycle = 0;
	double clockMs = 0.;
	double sourceClockMs = 0., sourceRate = 1., playbackRate = 1.;
	CLASS_MOVIE_CAMERA_SAMPLE cameraSample;
	double durationMs = 0.;
	double introDurationMs = 0.;
	double loopDurationMs = 0.;
	double activeIntroDurationMs = 0.;
	double activeLoopDurationMs = 0.;
	string status;
};

// 재생·카메라·자원은 Level이 소유한다. 이 세션은 같은 제품 재생 경로에
// transport 명령을 전달하고 그 소유자가 반환하는 시계를 읽는다.
// closure는 복사되어 저장되므로 참조로 잡은 대상은 세션보다 오래 살아야 한다. 모든 callback이 설정됐다고 가정하지 않는다.
// ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks에서 applyBox·beginAuthoring 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Process_HistoryRequest에서 inspection·redoAuthoring 값을 읽는다.
struct CLASS_SELECTION_PREVIEW_CALLBACKS final
{
	function<CLASS_SELECTION_PREVIEW_STATE()> state;
	function<void(size_t)> selectCategory;
	ISequencerAuthoringCommands* pAuthoring = nullptr;
	function<void()> stop;
	function<void(bool)> setPaused;
	function<bool(bool, double)> seek;
	function<bool(double)> setPlaybackRate;
	function<bool(const string&, bool, string&)> setRepeatMovie;
	function<shared_ptr<const CLASS_MOVIE_TIMELINE>(const string&, bool)> timeline;
	function<bool(string&)> beginAuthoring, saveAuthoring, reloadAuthoring, publishAuthoring;
	function<void(const CLASS_MOVIE_HISTORY_SELECTION&)> setHistorySelection;
	function<void()> finishHistory;
	function<bool(CLASS_MOVIE_HISTORY_SELECTION&, string&)> undoAuthoring, redoAuthoring;
	function<double(const string&, bool, double, bool)> mapTime;
	bool (*captureFreeCamera)(VALTAN_CINEMATIC_CAMERA_POSE&, string&) = nullptr;
	function<bool(const string&, bool, const string&, const string&, CLASS_MOVIE_AUTHORING_BOX&, string&)> editableBox;
	function<bool(const CLASS_MOVIE_AUTHORING_BOX&, const DATA_JSON_VALUE&, string&)> applyBox;
	function<bool(const CLASS_MOVIE_AUTHORING_BOX&, double, double, CLASS_MOVIE_TIMING_EDIT, string&)> editTiming;
	CLASS_MOVIE_INSPECTION_CALLBACKS inspection;
};

// CActionWorkbenchSessions가 이 세션을 소유하고 시퀀서의 Movie 슬롯에 등록한다.
unique_ptr<ICompositionWorkbenchSession> CreateClassSelectionWorkbenchSession(
	CLASS_SELECTION_PREVIEW_CALLBACKS callbacks = {});
NS_END
