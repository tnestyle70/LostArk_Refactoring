// 저작 세션이 Movie 검사·저작 도구를 현재 Level의 재생·편집 소유자에 연결한다.
// 소켓 선언을 Windows 계열 헤더보다 먼저 준비한다.
#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "imgui.h"
#include "DevTool_Manager.h"
#include "ActionWorkbenchSessions.h"

// callback 호출 때 현재 Level과 그 ID를 다시 확인한다.
#include "GameInstance.h"
// Character Select의 Movie 상태·저장·편집 명령을 기존 presentation에 전달한다.
#include "Level_CharacterSelect.h"
#include "ClassSelectionPresentation.h"
// 공용 검사 명령과 타임라인 snapshot을 callback 계약으로 사용한다.
#include "ClassMovieInspection.h"
#include "ClassSelectionTimeline.h"
// Effect 도구와 Sequencer shell에 기존 Movie callback 묶음을 설정한다.
#include "Effect_Tool.h"
#include "ClassSelectionWorkbenchSession.h"
#include "CompositionWorkbenchSession.h"
// 현재 자유 카메라의 상태를 확인하고 Movie camera key용 pose를 캡처한다.
#include "Camera_Free.h"
#include "CameraTool.h"

#ifdef _DEBUG
// Debug Effect Movie가 기존 발탄 입장 연출과 Map Tool 배경 편집으로 연결된다.
#include "Level_ValtanArena.h"
#include "MapTool.h"
#endif

NS_BEGIN(Client)

static auto Read_InspectionSelection(const string& classId, bool loop)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	if (level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		return level->Get_ClassSelectionPresentation().Get_WorldInspectionSelection(classId, loop);
	}

	return Client::CLASS_MOVIE_INSPECTION_SELECTION{};
}

static auto Read_InspectionState(const string& classId, bool loop)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		auto state = level->Get_ClassSelectionPresentation().Get_WorldInspection(classId, loop);
#ifdef _DEBUG
		state.backgroundAreaId = level->Get_ClassCinematicBackgroundArea(classId);
		state.canEditBackground = state.active && level->Get_ClassMovieId() == classId &&
								  !state.backgroundAreaId.empty() &&
								  level->Find_ClassCinematicBackgroundMapAssets(state.backgroundAreaId) != nullptr;
#endif
		return state;
	}

	Client::CLASS_MOVIE_INSPECTION_STATE state;
	state.classId = classId;
	state.loop = loop;
	state.status = "Enter Character Select to inspect Movie models.";

	return state;
}

static auto Read_InspectionTimeline(const string& classId, bool loop)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	if (level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		return level->Get_ClassSelectionPresentation().Get_WorldInspection(classId, loop, false);
	}

	Client::CLASS_MOVIE_INSPECTION_STATE state;
	state.classId = classId;
	state.loop = loop;
	state.status = "Enter Character Select to inspect Movie models.";

	return state;
}

static auto Execute_InspectionCommand(
	const string& classId, bool loop, const Client::CLASS_MOVIE_INSPECTION_COMMAND& command, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Movie inspection requires Character Select.";
		return false;
	}

	return level->Get_ClassSelectionPresentation().Inspect_World(classId, loop, command, status);
}

// 도구에 전달할 class movie 상태 조회·검사 명령 callback을 만든다.
// Level 포인터를 장기 보관하지 않고 호출 때 현재 Character Select를 확인하며 배경을 여는 명령만 개발 도구에서 빌린다.
Client::CLASS_MOVIE_INSPECTION_CALLBACKS CDevTool_Manager::Build_ClassMovieInspectionCallbacks()
{
	Client::CLASS_MOVIE_INSPECTION_CALLBACKS callbacks;
#ifdef _DEBUG
	callbacks.pAuthoring = this;
#endif
	// 선택 동기화와 카메라 표시에는 전체 모델·재질 목록을 만들지 않는다.
	// 호출 때 Level을 재확인하므로 도구 창이 남아 있어도 이전 Level 포인터를 보관하지 않는다.
	callbacks.selection = &Read_InspectionSelection;
	callbacks.state = &Read_InspectionState;
	// Timeline의 Mute/Solo/Exclude는 매 호출의 최신 owner 상태를 사용한다.
	// Inspector용 pose·재질 상세 투영을 생략할 뿐 Level 수명 확인과 명령 경로는 같다.
	callbacks.timelineState = &Read_InspectionTimeline;
	callbacks.command = &Execute_InspectionCommand;

	return callbacks;
}

// 기존 effect 도구를 Character Select와 발탄 입장 연출의 Level-owned player에 연결한다.
// play·seek·pause·선택 preview callback은 호출 때 현재 Level을 확인하고 불가 상태는 오류로 돌려준다.
#ifdef _DEBUG
static auto Read_EffectMovieState(const string& classId)
{
	CEffect_Tool::CLASS_MOVIE_STATE state;

	if (classId == "valtan.entrance")
	{
		auto* arena = CLevel_ValtanArena::Get_Active();

		// 판단 1. 현재 활성 레벨과 VALTAN_ARENA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
		if (!arena || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::VALTAN_ARENA))
		{
			state.status = "Enter Valtan Arena to inspect the entrance scene.";
			return state;
		}

		const auto& preview = arena->Debug_GetEffectCinematicState();
		state.available = preview.available;
		state.active = preview.active;
		state.paused = preview.paused;
		state.clockMs = preview.clockMs;
		state.durationMs = preview.durationMs;
		state.playbackRate = preview.playbackRate;
		state.selectionActive = preview.selectionActive;
		state.selectionRepeat = preview.selectionRepeat;
		state.status = preview.status;
		return state;
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		state.status = "Enter Character Select to edit this Movie.";
		return state;
	}

	const auto& preview = level->Get_ClassSelectionPresentation();
	state.available = level->Can_PlayClassCinematic() && preview.Has_Class(classId);
	state.active = preview.Is_Active() && preview.Get_ActiveClass() == classId;
	state.paused = preview.Is_Paused();
	state.loop = preview.Is_Looping();
	state.clockMs = preview.Get_ClockMs();
	state.durationMs = preview.Get_DurationMs();
	state.playbackRate = preview.Get_PlaybackRate();
	state.selectionActive = preview.Is_SelectionActive();
	state.selectionRepeat = preview.Is_SelectionRepeating();
	state.status = level->Get_ClassCinematicStatus();

	return state;
}

static auto Read_EffectMovieTimeline(const string& classId, bool loop) -> shared_ptr<const CLASS_MOVIE_TIMELINE>
{
	if (classId == "valtan.entrance")
	{
		auto* arena = CLevel_ValtanArena::Get_Active();

		return arena && !loop && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA)
				   ? arena->Debug_GetEffectCinematicTimeline()
				   : nullptr;
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT)
			   ? level->Get_ClassSelectionPresentation().Get_Timeline(classId, loop)
			   : nullptr;
}

static auto Play_EffectMovie(const string& classId, string& status)
{
	if (classId == "valtan.entrance")
	{
		auto* arena = CLevel_ValtanArena::Get_Active();

		// 판단 1. 현재 활성 레벨과 VALTAN_ARENA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
		if (!arena || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::VALTAN_ARENA))
		{
			status = "Enter Valtan Arena to play the entrance scene.";
			return false;
		}

		return arena->Debug_PlayEffectCinematic(status);
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Enter Character Select to play this Movie.";
		return false;
	}

	const auto& options = level->Get_ClassMovieOptions();
	const auto option = std::ranges::find(options, classId, &CHARACTER_SELECT_MOVIE_OPTION::classId);
	const bool played = option != options.end() &&
						level->Select_ClassMovieCategory(static_cast<size_t>(std::distance(options.begin(), option))) &&
						level->Can_PlayClassCinematic() && level->Play_ClassCinematic(classId);

	status = level->Get_ClassCinematicStatus();

	return played;
}

static auto Seek_EffectMovie(const string& classId, bool loop, double timeMs, string& status)
{
	if (classId == "valtan.entrance")
	{
		auto* arena = CLevel_ValtanArena::Get_Active();

		// 판단 1. 현재 활성 레벨과 VALTAN_ARENA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
		if (!arena || loop || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::VALTAN_ARENA))
		{
			status = "Enter Valtan Arena to scrub the entrance scene.";
			return false;
		}

		return arena->Debug_SeekEffectCinematic(timeMs, status);
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT) ||
		!level->Can_PlayClassCinematic())
	{
		status = "Wait for Character Select admission and close other character previews.";
		return false;
	}

	const auto& options = level->Get_ClassMovieOptions();
	const auto option = std::ranges::find(options, classId, &CHARACTER_SELECT_MOVIE_OPTION::classId);

	if (option == options.end() ||
		!level->Select_ClassMovieCategory(static_cast<size_t>(std::distance(options.begin(), option))))
	{
		status = "This Movie category is no longer available.";
		return false;
	}

	auto& preview = level->Get_ClassSelectionPresentation();

	// 판단 2. 공용 seek 전에 Level의 Play로 선택한 배경과 현재 연출을 먼저 준비한다.
	if ((!preview.Is_Active() || preview.Get_ActiveClass() != classId) && !level->Play_ClassCinematic(classId))
	{
		status = level->Get_ClassCinematicStatus();
		return false;
	}

	const bool sampled = preview.Seek(classId, loop, timeMs);

	if (sampled)
	{
		preview.Set_Paused(true);
	}

	status = level->Get_ClassCinematicStatus();

	return sampled;
}

static auto Pause_EffectMovie(bool paused)
{
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
	{
		arena->Debug_PauseEffectCinematic(paused);
		return;
	}

	if (auto* level = CLevel_CharacterSelect::Get_Active())
	{
		level->Get_ClassSelectionPresentation().Set_Paused(paused);
	}
}

static auto Stop_EffectMovie()
{
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
	{
		arena->Debug_StopEffectCinematic();
		return;
	}

	if (auto* level = CLevel_CharacterSelect::Get_Active())
	{
		level->Get_ClassSelectionPresentation().Stop();
	}
}

static auto Preview_MovieEffect(const EFFECT_DOCUMENT_DESC& document, string& status)
{
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
	{
		return arena->Debug_PreviewCinematicEffect(document, status);
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Movie Effect preview requires Character Select.";
		return false;
	}

	return level->Get_ClassSelectionPresentation().Preview_EffectDocument(document, status);
}

static auto Preview_MovieVisibility(
	const EFFECT_DOCUMENT_DESC& document, const vector<string>& drawElementIds, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Movie Element visibility requires Character Select.";
		return false;
	}

	return level->Get_ClassSelectionPresentation().Preview_EffectDocument(document, status, &drawElementIds);
}

static auto Play_MovieSelection(
	const string& classId,
	bool loop,
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& drawElementIds,
	double startAgeMs,
	double endAgeMs,
	bool repeat,
	string& status)
{
	if (classId == "valtan.entrance")
	{
		auto* arena = CLevel_ValtanArena::Get_Active();

		// 판단 1. 현재 활성 레벨과 VALTAN_ARENA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
		if (!arena || loop || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::VALTAN_ARENA))
		{
			status = "Enter Valtan Arena to play entrance Elements.";
			return false;
		}

		return arena
			->Debug_PlayCinematicEffectSelection(full, selected, drawElementIds, startAgeMs, endAgeMs, repeat, status);
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Enter Character Select to play Movie elements.";
		return false;
	}

	const auto& options = level->Get_ClassMovieOptions();
	const auto option = std::ranges::find(options, classId, &CHARACTER_SELECT_MOVIE_OPTION::classId);

	if (option == options.end() ||
		!level->Select_ClassMovieCategory(static_cast<size_t>(std::distance(options.begin(), option))))
	{
		status = "This Movie category is no longer available.";
		return false;
	}

	return level->Play_ClassCinematicSelection(
		classId,
		loop,
		full,
		selected,
		drawElementIds,
		startAgeMs,
		endAgeMs,
		repeat,
		status);
}

static auto Preview_MovieSelection(
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& drawElementIds,
	double startAgeMs,
	double endAgeMs,
	string& status)
{
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
	{
		return arena
			->Debug_PreviewCinematicEffectSelection(full, selected, drawElementIds, startAgeMs, endAgeMs, status);
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Movie Effect preview requires Character Select.";
		return false;
	}

	return level->Get_ClassSelectionPresentation()
		.Preview_EffectSelection(full, selected, drawElementIds, startAgeMs, endAgeMs, status);
}

static auto Select_MovieOccurrence(const string& trackId, string& status)
{
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
	{
		return arena->Debug_SelectCinematicEffectOccurrence(trackId, status);
	}

	status = "Effect occurrence selection requires the Valtan entrance editor.";

	return false;
}

static auto Set_EffectMovieRate(double rate)
{
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
	{
		return arena->Debug_SetEffectCinematicPlaybackRate(rate);
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT) &&
		   level->Get_ClassSelectionPresentation().Set_PlaybackRate(rate);
}

static auto Clear_MoviePreviews(string& status)
{
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
	{
		return arena->Debug_ClearCinematicEffectPreviews(status);
	}

	auto* level = CLevel_CharacterSelect::Get_Active();

	return !level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT) ||
		   level->Get_ClassSelectionPresentation().Clear_EffectPreviews(status);
}

void CDevTool_Manager::Connect_EffectMovieEditor()
{
	CEffect_Tool::CLASS_MOVIE_CALLBACKS movieCallbacks;
	movieCallbacks.state = &Read_EffectMovieState;
	movieCallbacks.timeline = &Read_EffectMovieTimeline;
	movieCallbacks.play = &Play_EffectMovie;
	movieCallbacks.seek = &Seek_EffectMovie;
	movieCallbacks.pause = &Pause_EffectMovie;
	movieCallbacks.stop = &Stop_EffectMovie;
	movieCallbacks.preview = &Preview_MovieEffect;
	movieCallbacks.previewVisibility = &Preview_MovieVisibility;
	movieCallbacks.playSelection = &Play_MovieSelection;
	movieCallbacks.previewSelection = &Preview_MovieSelection;
	movieCallbacks.selectEffectOccurrence = &Select_MovieOccurrence;
	movieCallbacks.setPlaybackRate = &Set_EffectMovieRate;
	movieCallbacks.clearPreviews = &Clear_MoviePreviews;
	movieCallbacks.inspection = Build_ClassMovieInspectionCallbacks();
	m_ToolWorkspace.Find_Effect()->Set_ClassMovieCallbacks(std::move(movieCallbacks));
}
#endif

static auto Read_SelectionState()
{
	CLASS_SELECTION_PREVIEW_STATE state;
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		state.status = "Enter Character Select from Lobby to preview this WORLD scene.";
		return state;
	}

	const auto& preview = level->Get_ClassSelectionPresentation();
	state.available = level->Can_PlayClassCinematic();

	// 판단 2. state.options에 넣을 값은 level->Get_ClassMovieOptions()의 각 항목에서 가져온다.
	for (const auto& option : level->Get_ClassMovieOptions())
	{
		state.options.push_back({option.id, option.label, option.classId});
	}

	state.selectedCategory = level->Get_SelectedClassMovieCategory();
	state.selectedClassId = level->Get_ClassMovieId();
	state.activeClassId = preview.Get_ActiveClass();
	state.selectedLabel = level->Get_ClassMovieLabel();
	state.authoringDirty = preview.Has_AuthoringChanges();
	state.authoringPublishPending = preview.Is_AuthoringPublishPending();
	state.authoringStatus = preview.Get_AuthoringStatus();
	state.authoringGeneration = preview.Get_AuthoringGeneration();
	state.canUndoAuthoring = preview.Can_UndoAuthoring();
	state.canRedoAuthoring = preview.Can_RedoAuthoring();
	state.active = preview.Is_Active();
	state.paused = preview.Is_Paused();
	state.looping = preview.Is_Looping();
	state.repeatMovie = preview.Get_RepeatMovie(state.selectedClassId);
	state.completedHold = preview.Is_CompletedHold();
	state.ownerToken = preview.Get_PlaybackToken();
	state.loopCycle = preview.Get_LoopCycle();
	state.clockMs = preview.Get_ClockMs();
	state.sourceClockMs = preview.Get_SourceClockMs();
	state.sourceRate = preview.Get_SourceRate();
	state.playbackRate = preview.Get_PlaybackRate();
	state.cameraSample = preview.Get_CameraSample();
	state.durationMs = preview.Get_DurationMs();
	state.introDurationMs = preview.Get_PhaseDurationMs(state.selectedClassId, false);
	state.loopDurationMs = preview.Get_PhaseDurationMs(state.selectedClassId, true);
	state.activeIntroDurationMs = preview.Get_PhaseDurationMs(state.activeClassId, false);
	state.activeLoopDurationMs = preview.Get_PhaseDurationMs(state.activeClassId, true);
	state.status = level->Get_ClassCinematicStatus();

	if (!level->Can_PlayClassCinematic())
	{
		state.status = "Close customizing or another preview and wait for the arena to finish connecting.";
	}

	return state;
}

static auto Select_MovieCategory(size_t category)
{
	if (auto* level = CLevel_CharacterSelect::Get_Active();
		level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		(void)level->Select_ClassMovieCategory(category);
	}
}

bool CDevTool_Manager::Play_SelectionMovie()
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || !level->Can_PlayClassCinematic() ||
		CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		return false;
	}

	if (m_ToolWorkspace.Find_Effect() && m_ToolWorkspace.Find_Effect()->Is_EditingClassMovie(level->Get_ClassMovieId()))
	{
		return m_ToolWorkspace.Find_Effect()->Play_ClassMovie();
	}

	return level->Play_ClassCinematic(level->Get_ClassMovieId());
}

static auto Stop_SelectionMovie()
{
	if (auto* level = CLevel_CharacterSelect::Get_Active();
		level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		level->Get_ClassSelectionPresentation().Stop();
	}
}

static auto Pause_SelectionMovie(bool paused)
{
	if (auto* level = CLevel_CharacterSelect::Get_Active();
		level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		level->Get_ClassSelectionPresentation().Set_Paused(paused);
	}
}

static auto Seek_SelectionMovie(bool loop, double timeMs)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Can_PlayClassCinematic() &&
		   CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT) &&
		   level->Get_ClassSelectionPresentation().Seek(level->Get_ClassMovieId(), loop, timeMs);
}

static auto Set_SelectionRate(double rate)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT) &&
		   level->Get_ClassSelectionPresentation().Set_PlaybackRate(rate);
}

static auto Set_SelectionRepeat(const string& classId, bool repeat, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Open Character Select to change Movie repeat.";
		return false;
	}

	return level->Get_ClassSelectionPresentation().Set_RepeatMovie(classId, repeat, status);
}

static auto Read_SelectionTimeline(const string& classId, bool loop) -> shared_ptr<const CLASS_MOVIE_TIMELINE>
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT)
			   ? level->Get_ClassSelectionPresentation().Get_Timeline(classId, loop)
			   : nullptr;
}

static auto Begin_MovieEditing(string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Get_ClassSelectionPresentation().Begin_Authoring(status);
}

static auto Set_MovieHistorySelection(const CLASS_MOVIE_HISTORY_SELECTION& selection)
{
	if (auto* level = CLevel_CharacterSelect::Get_Active();
		level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		level->Get_ClassSelectionPresentation().Set_AuthoringHistorySelection(selection);
	}
}

static auto Finish_MovieHistory()
{
	if (auto* level = CLevel_CharacterSelect::Get_Active();
		level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		level->Get_ClassSelectionPresentation().Finish_AuthoringHistory();
	}
}

static auto Undo_MovieEditing(CLASS_MOVIE_HISTORY_SELECTION& selection, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Enter Character Select before restoring Movie edits.";
		return false;
	}

	return level->Get_ClassSelectionPresentation().Undo_Authoring(selection, status);
}

static auto Redo_MovieEditing(CLASS_MOVIE_HISTORY_SELECTION& selection, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Enter Character Select before restoring Movie edits.";
		return false;
	}

	return level->Get_ClassSelectionPresentation().Redo_Authoring(selection, status);
}

static auto Read_EditableMovieBox(
	const string& classId,
	bool loop,
	const string& kind,
	const string& id,
	CLASS_MOVIE_AUTHORING_BOX& out,
	string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Get_ClassSelectionPresentation().Get_AuthoringBox(classId, loop, kind, id, out, status);
}

static auto Apply_MovieBox(const CLASS_MOVIE_AUTHORING_BOX& before, const DATA_JSON_VALUE& value, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Get_ClassSelectionPresentation().Apply_AuthoringBox(before, value, status);
}

static auto Save_MovieEditing(string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Get_ClassSelectionPresentation().Save_Authoring(status, false);
}

static auto Publish_MovieEditing(string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Get_ClassSelectionPresentation().Publish_Authoring(status);
}

static auto Map_MovieTime(const string& classId, bool loop, double timeMs, bool toSource)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level ? level->Get_ClassSelectionPresentation().Map_TimelineTime(classId, loop, timeMs, toSource) : -1.;
}

static auto Capture_MovieCamera(VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	// 판단 1. 현재 활성 레벨과 CHARACTER_SELECT의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Open the Character Select movie to capture its free camera.";
		return false;
	}

	const auto camera = level->Get_DebugCamera();

	if (!camera || camera->Is_FollowRequested() || camera->Is_PresentationOverrideActive())
	{
		status = "Switch to Movie Free camera (F6) before capturing a key.";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE captured;

	if (!CCameraTool::Capture_ViewPose(captured))
	{
		status = "The current free camera pose is invalid.";
		return false;
	}

	pose = captured;
	status.clear();

	return true;
}

static auto Edit_MovieTiming(
	const CLASS_MOVIE_AUTHORING_BOX& box, double start, double end, CLASS_MOVIE_TIMING_EDIT gesture, string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Get_ClassSelectionPresentation().Edit_AuthoringTiming(box, start, end, gesture, status);
}

static auto Reload_MovieEditing(string& status)
{
	auto* level = CLevel_CharacterSelect::Get_Active();

	return level && level->Get_ClassSelectionPresentation().Reload_Authoring(status);
}

bool CDevTool_Manager::Open_MovieEffectEditor(const string& classId, bool loop, const string& assetId, string& status)
{
	// 판단 1. End_WorkbenchFrame에서 이 반환값을 받으면 m_OwnsPlayback 값을 갱신한다.
	if (FAILED(Open_DebugTool(DEBUG_TOOL::EFFECT)) || !m_ToolWorkspace.Find_Effect() ||
		!m_ToolWorkspace.Find_Effect()->Open_ClassMovie(classId, loop, assetId))
	{
		status = "The Movie Effect could not be opened. Inspect V1 Movie status; current unsaved work is preserved.";
		return false;
	}

	SetInputOwner(DEBUG_TOOL::EFFECT);
	status = "Movie Effect opened in V1. Edit Elements with the Movie actors; Play All replays the complete Movie.";

	return true;
}

// Sequencer 생성 직후 기존 Movie 상태·저작 callback을 한 번 연결한다.
void CDevTool_Manager::Connect_SequencerMovieCallbacks()
{
	CLASS_SELECTION_PREVIEW_CALLBACKS classSelection;
	classSelection.state = &Read_SelectionState;
	classSelection.selectCategory = &Select_MovieCategory;
	classSelection.pAuthoring = this;
	classSelection.stop = &Stop_SelectionMovie;
	classSelection.setPaused = &Pause_SelectionMovie;
	classSelection.seek = &Seek_SelectionMovie;
	classSelection.setPlaybackRate = &Set_SelectionRate;
	classSelection.setRepeatMovie = &Set_SelectionRepeat;
	classSelection.timeline = &Read_SelectionTimeline;
	classSelection.beginAuthoring = &Begin_MovieEditing;
	classSelection.setHistorySelection = &Set_MovieHistorySelection;
	classSelection.finishHistory = &Finish_MovieHistory;
	classSelection.undoAuthoring = &Undo_MovieEditing;
	classSelection.redoAuthoring = &Redo_MovieEditing;
	classSelection.editableBox = &Read_EditableMovieBox;
	classSelection.applyBox = &Apply_MovieBox;
	classSelection.saveAuthoring = &Save_MovieEditing;
	classSelection.publishAuthoring = &Publish_MovieEditing;
	classSelection.mapTime = &Map_MovieTime;
	classSelection.captureFreeCamera = &Capture_MovieCamera;
	classSelection.editTiming = &Edit_MovieTiming;
	classSelection.reloadAuthoring = &Reload_MovieEditing;
	classSelection.inspection = Build_ClassMovieInspectionCallbacks();
	m_ActionWorkbenches.Set_ClassSelectionSession(CreateClassSelectionWorkbenchSession(std::move(classSelection)));
}

#ifdef _DEBUG
// Movie 배경 열기 요청을 현재 Character Select와 Map Tool의 기존 소유권 경계로 전달한다.
bool CDevTool_Manager::Open_ClassMovieBackground(const string& classId, const string& expectedAreaId, string& status)
{
	auto* level = dynamic_cast<CLevel_CharacterSelect*>(CGameInstance::Get().Get_CurrentLevel());

	const auto levelId = CGameInstance::Get().Get_CurrentLevelID();

	// 판단 1. level의 멤버 Get_ClassSelectionPresentation에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!level || levelId != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		status = "Background editing requires the active Character Select Movie.";
		return false;
	}

	auto& preview = level->Get_ClassSelectionPresentation();
	const string currentAreaId = level->Get_ClassCinematicBackgroundArea(classId);

	// 판단 2. Open_ClassMovieBackground도 expectedAreaId를 사용하므로 먼저 Find_ClassCinematicBackgroundMapAssets의
	// 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!preview.Is_Active() || preview.Get_ActiveClass() != classId || level->Get_ClassMovieId() != classId ||
		expectedAreaId.empty() || currentAreaId != expectedAreaId ||
		!level->Find_ClassCinematicBackgroundMapAssets(expectedAreaId))
	{
		status =
			"The Movie or its loaded background changed. Refresh the Movie inspector; the current Map Tool draft was preserved.";
		return false;
	}

	if (!m_ToolWorkspace.Open_Map(m_pDevice.Get(), m_pContext.Get()) || !m_ToolWorkspace.Find_Map())
	{
		status = "Map Tool could not be prepared; the Movie preview was preserved.";
		return false;
	}

	if (!m_ToolWorkspace.Find_Map()->Open_ClassMovieBackground(expectedAreaId, status))
	{
		return false;
	}

	string cameraStatus;

	if (!preview.Set_InspectionFreeCamera(true, cameraStatus))
	{
		status += " Free camera handoff failed: " + cameraStatus;
	}

	if (preview.Get_WorldInspectionSelection(classId, preview.Is_Looping()).pickArmed)
	{
		CLASS_MOVIE_INSPECTION_COMMAND cancelPick;
		cancelPick.action = CLASS_MOVIE_INSPECTION_ACTION::PICK_IN_SCENE;
		cancelPick.enabled = false;
		(void)preview.Inspect_World(classId, preview.Is_Looping(), cancelPick, cameraStatus);
	}

	Set_DebugToolVisible(DEBUG_TOOL::MAP, true);
	SetInputOwner(DEBUG_TOOL::MAP);
	RequestFocus(DEBUG_TOOL::MAP);

	return true;
}

#endif

NS_END
