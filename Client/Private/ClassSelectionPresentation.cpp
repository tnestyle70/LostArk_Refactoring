// 캐릭터 선택 Movie를 로드해 공용 시계로 월드·카메라·재질·조명·이펙트를 재생하고 표시용 타임라인을 구성한다.

#include "ClassSelectionPresentation.h"
#include "Client_StdDefines.h"
#include "MovieDataParser.h"
#include "Camera_Free.h"
#include "Animation.h"
#include "BinaryAsset/WModelDecoder.h"
#include "RuntimeAssetRoot.h"
#include "ProjectDataRoot.h"
#include "WorldSequenceObject.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Effect_LightPresentation.h"
#include "Presentation_Manager.h"
#include "SourceCharacterMaterialParameters.h"

NS_BEGIN(Client)
class CClassSelectionLightFrame final : public Engine::IPresentationProvider
{
public:
	// 캐릭터 선택 무대에서 이번 프레임에 준비한 조명을 표현 관리자에 제출한다. 임시 조명 제출 실패를 E_FAIL로 전달한다.
	HRESULT Submit_Presentation() override
	{
		// 판단 1. 가상 호출 경로 · CClassSelectionLightFrame::Submit_Presentation(ClassSelectionPresentation.cpp)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
		auto& presentation = Engine::CPresentation_Manager::Get();
		presentation.Register_ProviderSubmissionExpectation(lights.size(), lights.size(), 0u, 0u);

		for (const auto& light : lights)
		{
			if (FAILED(presentation.Add_TransientLight(light)))
			{
				return E_FAIL;
			}
		}

		return S_OK;
	}
	vector<Engine::LIGHT_DESC> lights;
};
static constexpr uint64_t CAMERA_OWNER = 0x434C41535353454Cull;
static constexpr wchar_t MOVIE_MANIFEST[] = L"Camera/ClassSelection.cinematics.json";
// 표현 명령은 메인 스레드에서 처리한다. 토큰은 레벨 인스턴스가
// 바뀌어도 사용자 재생 요청을 식별하며 카메라 루프가 반복될 때는 바뀌지 않는다.
static uint64_t g_NextPlaybackToken = 0u;

CClassSelectionPresentation::~CClassSelectionPresentation()
{
	Clear();
}

// 재생 배율은 유한한 0.05~2 값만 채택한다. 범위 밖이면 기존 배율을 유지하고 false를 반환한다.
bool CClassSelectionPresentation::Set_PlaybackRate(const double rate)
{
	// 판단 1. rate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(rate) || rate < .05 || rate > 2.)
	{
		return false;
	}

	m_PlaybackRate = rate;

	return true;
}

// m_Scene ? (m_Looping 조건을 만족하는 경우 m_Scene->loop : m_Scene->intro).SourceTimeMs(m_ElapsedMs)를 반환한다. 그 밖에는 0.를 반환한다.
double CClassSelectionPresentation::Get_SourceClockMs() const
{
	return m_Scene ? (m_Looping ? m_Scene->loop : m_Scene->intro).SourceTimeMs(m_ElapsedMs) : 0.;
}

// 편집기는 현재 키 구간의 기울기(원본 ms / 무비 ms)와 사용자가 정한 재생 배율을 따로 표시한다.
double CClassSelectionPresentation::Get_SourceRate() const
{
	// 판단 1. m_Scene의 멤버 loop에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Scene)
	{
		return 1.;
	}

	const auto& phase = m_Looping ? m_Scene->loop : m_Scene->intro;

	if (!phase.Uses_ClockCurve())
	{
		return 1.;
	}

	auto right = std::upper_bound(
		phase.clockKeys.begin(),
		phase.clockKeys.end(),
		m_ElapsedMs,
		[](double time, const auto& key)
		{
			return time < key.timeMs;
		});

	if (right == phase.clockKeys.begin())
	{
		++right;
	}

	if (right == phase.clockKeys.end())
	{
		--right;
	}

	const auto& left = *(right - 1);

	return (right->sourceMs - left.sourceMs) / (right->timeMs - left.timeMs);
}

// 직접 호출 · CClassSelectionPresentation::Edit_AuthoringTiming(ClassSelectionPresentation_Authoring.cpp)
shared_ptr<const CLASS_MOVIE_TIMELINE> CClassSelectionPresentation::Get_Timeline(
	const string& classId, const bool loop) const
{
	const auto key = std::make_pair(classId, loop);

	if (const auto found = m_Timelines.find(key); found != m_Timelines.end())
	{
		return found->second;
	}

	const auto& scenes = m_Authoring ? m_Authoring->scenes : m_Scenes;
	const auto scene = std::find_if(
		scenes.begin(),
		scenes.end(),
		[&classId](const auto& value)
		{
			return value.classId == classId;
		});

	// 판단 1. scenes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 {}를 반환한다.
	if (scene == scenes.end())
	{
		return {};
	}

	const auto& phase = loop ? scene->loop : scene->intro;
	const auto& document = m_Authoring ? m_Authoring->document : m_Resources.Get_Document();
	auto timeline = std::make_shared<CLASS_MOVIE_TIMELINE>();
	timeline->classId = classId;
	timeline->loop = loop;
	timeline->movieDurationMs = phase.WallDurationMs();
	timeline->sourceDurationMs = phase.durationMs;
	timeline->timeControlEnabled = phase.timeControlEnabled;

	auto box = [&phase](string id, string label, string resource, double start, double end)
	{
		CLASS_MOVIE_TIMELINE_BOX value;
		value.id = std::move(id);
		value.label = std::move(label);
		value.resource = std::move(resource);
		value.sourceStartMs = start;
		value.sourceEndMs = end;
		value.movieStartMs = phase.MovieTimeMs(start);
		value.movieEndMs = phase.MovieTimeMs(end);
		return value;
	};
	auto add = [&timeline](const char* kind, string id, string label, CLASS_MOVIE_TIMELINE_BOX&& value)
	{
		const auto row = std::find_if(
			timeline->rows.begin(),
			timeline->rows.end(),
			[&](const auto& item)
			{
				return item.kind == kind && item.id == id;
			});

		if (row != timeline->rows.end())
		{
			row->boxes.push_back(std::move(value));
		}
		else
		{
			timeline->rows.push_back({kind, std::move(id), std::move(label), {std::move(value)}});
		}
	};

	add("World Model",
		"background",
		"Background",
		box("background", scene->backgroundAreaId, scene->backgroundAreaId, 0., phase.durationMs));

	// 판단 2. value.keyMovieTimes에 넣을 값은 phase.instanceIds의 각 항목에서 가져온다.
	for (const auto& id : phase.instanceIds)
	{
		const auto* instance = document.Find_Instance(id);
		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		// 판단 2-1. sequence의 멤버 tracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!sequence)
		{
			continue;
		}

		// 판단 2-2. 무비 소유자가 각 인스턴스의 시각을 현재 단계 원본의 밀리초 단위로 지정한다.
		for (const auto& track : sequence->tracks)
		{
			const auto binding = std::find_if(
				instance->bindings.begin(),
				instance->bindings.end(),
				[&track](const auto& value)
				{
					return value.slotId == track.slotId;
				});
			const auto* resource =
				binding == instance->bindings.end() ? nullptr : document.Find_ObjectResource(binding->targetId);
			auto value =
				box(CLASS_MOVIE_TIMELINE::Make_ModelBoxId(id, track.slotId),
					resource ? resource->displayName : track.slotId,
					resource ? resource->modelAssetId : (binding == instance->bindings.end() ? id : binding->targetId),
					0.,
					sequence->durationMs);

			// 판단 2-2-1. value.keyMovieTimes에 넣을 값은 track.keys의 각 항목에서 가져온다.
			for (const auto& frame : track.keys)
			{
				value.keyMovieTimes.push_back(phase.MovieTimeMs(frame.timeMs));
			}

			add("World Model", value.id, value.label, std::move(value));
		}

		for (size_t i = 0; i < sequence->animationTracks.size(); ++i)
		{
			const auto& track = sequence->animationTracks[i];
			double end = sequence->durationMs;

			for (const auto& next : sequence->animationTracks)
			{
				if (next.slotId == track.slotId && next.startMs > track.startMs)
				{
					end = (std::min)(end, double(next.startMs));
				}
			}

			const double holdEnd = end;
			double nativeMs = 0.;
			const auto binding = std::find_if(
				instance->bindings.begin(),
				instance->bindings.end(),
				[&](const auto& value)
				{
					return value.slotId == track.slotId;
				});
			const auto* resource =
				binding == instance->bindings.end() ? nullptr : document.Find_ObjectResource(binding->targetId);

			if (resource)
			{
				const auto [entry, added] = m_AnimationDurations.try_emplace(resource->modelAssetId);

				if (added)
				{
					vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> catalog;
					string error;
					const auto path = CRuntimeAssetRoot::Resolve(resource->modelAssetId);

					if (!path.empty() && Engine::CWModelDecoder::Read_AnimationCatalog(path, catalog, error))
					{
						for (const auto& clip : catalog)
						{
							entry->second.emplace(
								clip.name,
								double(clip.durationTicks) / Engine::CAnimation::COOKED_TICK_RATE * 1000.);
						}
					}
				}

				const auto clip = entry->second.find(track.clipName);

				// 판단 2-3. clip가 entry->second의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (clip != entry->second.end())
				{
					nativeMs = clip->second;
				}
			}

			const double sourceOut = track.sourceEndMs ? double(track.sourceEndMs) : nativeMs;

			if (!track.loop && sourceOut > track.sourceStartMs)
			{
				end = (std::min)(end, track.startMs + (sourceOut - track.sourceStartMs) / track.playbackRate);
			}

			auto value =
				box(id + ".animation." + std::to_string(i),
					track.displayName.empty() ? track.clipName : track.displayName,
					track.clipName,
					track.startMs,
					end);

			value.playbackRate = track.playbackRate;
			value.sourceOffsetMs = track.sourceStartMs;
			value.nativeDurationMs = nativeMs;
			value.sourceClipEndMs = sourceOut;
			value.modelTransformBoxId = CLASS_MOVIE_TIMELINE::Make_ModelBoxId(id, track.slotId);
			value.loopAnimation = track.loop;
			value.movieHoldEndMs = phase.MovieTimeMs(holdEnd);
			add("Animation",
				id + ".animation-slot." + track.slotId,
				sequence->displayName + " / " + track.slotId,
				std::move(value));
		}

		for (const auto& track : sequence->soundTracks)
		{
			const double birthMs = instance->startDelayMs + track.startMs / double(instance->playbackSpeed);
			auto value = box(id + "." + track.soundTrackId, track.soundTrackId, track.assetId, birthMs, birthMs);
			value.movieEndMs = value.movieStartMs + track.durationMs / double(instance->playbackSpeed);
			value.sourceEndMs = phase.SourceTimeMs(value.movieEndMs);
			value.playbackRate = instance->playbackSpeed;
			value.sourceOffsetMs = track.sourceStartMs;
			add("Sound", id + "." + track.soundTrackId, sequence->displayName, std::move(value));
		}
	}

	CLASS_MOVIE_TIMELINE_ROW cameras{"Camera", "camera", "Director", {}};

	for (const auto& track : phase.cameras)
	{
		auto value = box(track.id, track.label, track.source, track.startMs, track.startMs + track.cue.iDurationMs);
		value.camera = track;

		for (const auto& frame : track.cue.Keyframes)
		{
			value.keyMovieTimes.push_back(phase.MovieTimeMs(track.startMs + frame.iTimeMs));
		}

		cameras.boxes.push_back(std::move(value));
	}

	timeline->rows.push_back(std::move(cameras));

	for (const auto& track : phase.effects)
	{
		add("Effect",
			track.effectId,
			track.effectId,
			box(track.effectId, track.effectId, track.assetId, track.startMs, track.endMs));
	}

	for (const auto& track : phase.materialTracks)
	{
		for (const auto& curve : track.curves)
		{
			auto value =
				box(track.instanceId + "." + track.slotId + "." + curve.parameter,
					curve.parameter,
					track.materialName,
					0.,
					phase.durationMs);

			value.modelTransformBoxId = CLASS_MOVIE_TIMELINE::Make_ModelBoxId(track.instanceId, track.slotId);

			for (const auto& frame : curve.keys)
			{
				value.keyMovieTimes.push_back(phase.MovieTimeMs(frame.timeMs));
			}

			add("Material", value.id, track.materialName + " / " + curve.parameter, std::move(value));
		}
	}

	for (const auto& track : phase.lights)
	{
		auto value = box(track.lightId, track.lightId, "Point light", 0., phase.durationMs);

		for (const auto& frame : track.keys)
		{
			value.keyMovieTimes.push_back(phase.MovieTimeMs(frame.timeMs));
		}

		add("Light", value.id, value.label, std::move(value));
	}

	auto clock = box("movie-clock", "Source time dilation", "Movie clock -> source clock", 0., phase.durationMs);

	if (phase.Uses_ClockCurve())
	{
		for (const auto& frame : phase.clockKeys)
		{
			clock.keyMovieTimes.push_back(frame.timeMs);
		}
	}

	add("Time Control", "movie-clock", "Source time dilation", std::move(clock));
	m_Timelines.emplace(key, timeline);

	return timeline;
}

// 직접 호출 · CClassSelectionPresentation::Edit_AuthoringTiming(ClassSelectionPresentation_Authoring.cpp)
// scenes에서 classId 값이 classId와 일치하는 항목을 찾는다.
double CClassSelectionPresentation::Map_TimelineTime(
	const string& classId, const bool loop, const double timeMs, const bool toSource) const
{
	// 판단 1. timeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(timeMs))
	{
		return -1.;
	}

	const auto& scenes = m_Authoring ? m_Authoring->scenes : m_Scenes;
	const auto scene = std::find_if(
		scenes.begin(),
		scenes.end(),
		[&](const auto& value)
		{
			return value.classId == classId;
		});

	// 판단 2. scenes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 -1.를 반환한다.
	if (scene == scenes.end())
	{
		return -1.;
	}

	const auto& phase = loop ? scene->loop : scene->intro;

	return toSource ? phase.SourceTimeMs(timeMs) : phase.MovieTimeMs(timeMs);
}

// m_Scenes의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool CClassSelectionPresentation::Has_Class(const string& classId) const
{
	return std::any_of(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&classId](const SCENE& scene)
		{
			return scene.classId == classId;
		});
}

bool CClassSelectionPresentation::Parse(
	const DATA_JSON_VALUE& root, const string& areaId, vector<SCENE>& out, string& error)
{
	return CMovieDataParser::Parse(root, areaId, out, error);
}

// 로딩 단계에서 실제 장면을 읽고 중복을 제거한 이펙트 ID만 준비 목록에 전달한다.
bool CClassSelectionPresentation::Load_EffectTargets(const string& areaId, vector<string>& out, string& error)
{
	vector<SCENE> scenes;

	if (!CMovieDataParser::Load(CProjectDataRoot::Resolve(MOVIE_MANIFEST), areaId, scenes, error))
	{
		return false;
	}

	set<string> ids;

	for (const auto& scene : scenes)
	{
		for (const auto* phase : {&scene.intro, &scene.loop})
		{
			// 판단 1. phase->effects에는 개별 적용 대상이 들어 있다. ids.insert 호출은 그 목록에서 꺼낸 항목마다 수행한다.
			for (const auto& effect : phase->effects)
			{
				ids.insert(effect.assetId);
			}
		}
	}

	out.assign(ids.begin(), ids.end());

	return true;
}

bool CClassSelectionPresentation::Load_BackgroundAreas(
	const string& areaId, const string& fallbackAreaId, vector<string>& outAreaIds, string& outStatus)
{
	vector<SCENE> scenes;

	if (!CMovieDataParser::Load(CProjectDataRoot::Resolve(MOVIE_MANIFEST), areaId, scenes, outStatus))
	{
		return false;
	}

	vector<string> staged;
	set<string> seen;

	// 판단 1. staged에 넣을 값은 scenes의 각 항목에서 가져온다.
	for (const auto& scene : scenes)
	{
		const auto& background = scene.backgroundAreaId.empty() ? fallbackAreaId : scene.backgroundAreaId;

		if (!CMovieDataParser::Is_ValidBackgroundArea(background))
		{
			outStatus = "Class selection background Area is not configured for " + scene.classId + ".";
			return false;
		}

		if (seen.insert(background).second)
		{
			staged.push_back(background);
		}
	}

	outAreaIds = std::move(staged);
	outStatus.clear();

	return true;
}

// CProjectDataRoot::Resolve에 L"Camera/ClassSelection.cinematics.json"를 인자로 전달한다.
bool CClassSelectionPresentation::Is_Configured()
{
	error_code error;

	return std::filesystem::is_regular_file(CProjectDataRoot::Resolve(MOVIE_MANIFEST), error);
}

// 직접 호출 · CDevTool_Manager::Open_ClassMovieBackground(ClassMovieAuthoring.cpp)
// m_Scene 조건을 만족하는 경우 m_Scene->classId를 반환한다. 그 밖에는 empty를 반환한다.
const string& CClassSelectionPresentation::Get_ActiveClass() const
{
	static const string empty;

	return m_Scene ? m_Scene->classId : empty;
}

// 직접 호출 · CLevel_CharacterSelect::Resolve_ClassCinematicBackgroundArea(Level_CharacterSelect.cpp)
// m_Scenes에서 classId 값이 classId와 일치하는 항목을 찾는다.
const string& CClassSelectionPresentation::Get_BackgroundAreaId(const string& classId) const
{
	static const string empty;
	const auto scene = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&classId](const SCENE& value)
		{
			return value.classId == classId;
		});

	return scene == m_Scenes.end() ? empty : scene->backgroundAreaId;
}

bool CClassSelectionPresentation::Play(const string& classId)
{
	// 판단 1. 편집기를 열 때는 원본을 초안으로 읽기만 한다. 명시적으로 Play를 누르면
	// 이미 읽은 세대를 승인해 파일을 다시 읽거나 미저장 편집을 버리지 않는다.
	if (m_Authoring && !m_Authoring->appliedToPreview)
	{
		if (!Prepare_Authoring(m_Authoring->scenes, m_Authoring->document, m_Status) ||
			!Commit_Authoring(m_Authoring->scenes, m_Authoring->document, m_Status))
		{
			return false;
		}
	}

	const auto scene = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&classId](const SCENE& value)
		{
			return value.classId == classId;
		});

	// 판단 2. m_Scenes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (scene == m_Scenes.end())
	{
		m_Status = "No admitted class selection cinematic for " + classId + ".";
		return false;
	}

	const auto previousSelection = std::exchange(m_Selection, nullopt);
	const bool previousFreeCamera = std::exchange(m_InspectionFreeCamera, false);
	const bool started = Start_Phase(*scene, false, 0., 0u, false);

	if (!started)
	{
		m_Selection = previousSelection;
		m_InspectionFreeCamera = previousFreeCamera;
	}

	if (started)
	{
		m_DeferAdvance = true;
		m_PlaybackToken = ++g_NextPlaybackToken;
	}

	return started;
}

void CClassSelectionPresentation::Stop()
{
	const bool wasActive = Is_Active();

	m_InspectionPickArmed = false;
	Stop_Effects();

	// 판단 1. 이 프레임에 이미 제공자가 등록됐을 수 있다. 객체는 유지한 채 제공할 데이터만 비운다.
	if (m_LightFrame)
	{
		m_LightFrame->lights.clear();
	}

	if (m_Active)
	{
		m_Active->Stop_All(m_Targets, true);
	}

	m_Active.reset();

	if (m_OwnsCamera)
	{
		// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto camera = m_Camera.lock())
		{
			camera->End_PresentationOverride(CAMERA_OWNER);
		}
	}

	m_OwnsCamera = false;
	m_InspectionFreeCamera = false;
	m_Scene = nullptr;
	m_ElapsedMs = 0.;
	m_LoopCycle = 0u;
	m_Looping = false;
	m_Paused = false;
	m_CompletedHold = false;
	m_DeferAdvance = false;
	m_PlaybackToken = 0u;
	m_CameraSample = {};

	if (wasActive)
	{
		m_Status = "Class selection cinematic stopped.";
	}
}

// m_EffectPreviews, m_Scenes, m_Timelines를 비우고 m_InspectionShowEffects 값을 true로 되돌린다.
void CClassSelectionPresentation::Clear()
{
	Stop();
	m_Authoring.reset();
	m_EffectPreviews.clear();
	m_Selection.reset();
	m_Resources.Clear();
	m_Targets = {};
	m_Camera.reset();
	m_LightFrame.reset();
	m_Scenes.clear();
	m_Timelines.clear();
	m_AnimationDurations.clear();
	m_PlaybackRate = 1.;
	m_InspectionClass.clear();
	m_InspectionSelectedInstance.clear();
	m_InspectionSelectedSlot.clear();
	m_InspectionSoloObject.clear();
	m_InspectionMutedObjects.clear();
	m_InspectionStatus.clear();
	m_InspectionPickedMesh = UINT32_MAX;
	m_InspectionShowBackground = m_InspectionShowEffects = true;
}

// 직접 호출 · CLevel_CharacterSelect::Update_ShowcasePresentation(Level_CharacterSelect.cpp)
void CClassSelectionPresentation::Update(const float deltaSeconds)
{
	// Engine::CProfilerScope movieScope(Engine::CGameInstance::Get().Get_Profiler(), "ClassMovie.Update");
	Poll_AuthoringPublish();

	if (!m_Active || !m_Scene)
	{
		return;
	}

	Update_InspectionCameraMode();

	// 판단 1. deltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.f)
	{
		Fail("Invalid class selection frame time.");
		return;
	}

	if (m_CompletedHold)
	{
		// 판단 2. 시계를 진행하지 않은 채 유지 중인 조명과 검사 모드의 변경 사항을 다시 제출한다.
		if (!Sample_Frame())
		{
			Fail(m_Status);
		}

		return;
	}

	// 시각 미리보기용 시계이므로 로드·디버거 중단 시간은 일시정지로 처리한다. 한
	// 프레임에 긴 파티클 이력을 처음부터 재생하지 않으며 서버 시간은 영향을 받지 않는다.
	const double deltaMs =
		(m_Paused || m_DeferAdvance) ? 0. : (std::min)(static_cast<double>(deltaSeconds), .25) * 1000. * m_PlaybackRate;

	m_DeferAdvance = false;
	m_Active->Update_SoundTails(static_cast<float>(deltaMs * .001));
	m_ElapsedMs += deltaMs;

	if (!m_Paused && deltaMs > 0. && m_Selection && m_Selection->bounded && m_ElapsedMs >= m_Selection->endMs)
	{
		On_SelectionPlaybackEnd();
		return;
	}

	const auto& phase = m_Looping ? m_Scene->loop : m_Scene->intro;
	const uint32_t holdSourceEndMs = m_Scene->HoldSourceEndMs(m_Looping);
	const double completionMs = m_Scene->repeatMovie ? phase.WallDurationMs() : phase.MovieTimeMs(holdSourceEndMs);

	if (!m_Paused && m_ElapsedMs >= completionMs)
	{
		On_PhasePlaybackEnd(phase, holdSourceEndMs);
		return;
	}

	if (!Sample_Frame())
	{
		Fail(m_Status);
	}
}

// 호출 위치 · CClassSelectionPresentation::Start_Phase
void CClassSelectionPresentation::Set_Paused(const bool paused)
{
	// 판단 1. 정상 종료한 무비는 마지막 장면을 보존한다. 일시정지처럼 이어 재생하지
	// 않고 Play나 명시적 Seek가 새 실행 주기를 시작한다.
	if (m_CompletedHold && !paused)
	{
		return;
	}

	m_Paused = paused;

	if (m_Active)
	{
		m_Active->Set_Paused(paused);
	}
}

// 호출 위치 · CClassSelectionPresentation::Update_InspectionCameraMode
// free 값이 m_InspectionFreeCamera와 같은 경우 true를 반환한다. true 값을 m_OwnsCamera에 기록한다. camera->Set_FollowEnabled에 true를 인자로 전달한다.
bool CClassSelectionPresentation::Set_InspectionFreeCamera(const bool free, string& status)
{
	if (!m_Active || !m_Scene)
	{
		status = "Play a Movie before changing its inspection camera.";
		return false;
	}

	const auto camera = m_Camera.lock();

	// 판단 1. camera의 멤버 End_PresentationOverrideAtCurrentPose에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		status = "The Movie camera is unavailable; playback was preserved.";
		return false;
	}

	if (free == m_InspectionFreeCamera)
	{
		status = free ? "Movie free inspection is already active." : "Movie camera is already active.";
		return true;
	}

	if (free)
	{
		if (!camera->End_PresentationOverrideAtCurrentPose(CAMERA_OWNER))
		{
			status = "Another presentation owns the camera; Movie inspection was preserved.";
			return false;
		}

		camera->Set_FollowEnabled(false);
		m_OwnsCamera = false;
		m_InspectionFreeCamera = true;
		status = "Free camera inspects the current Movie. F6 returns to its camera without restarting.";
		return true;
	}

	if (!camera->Begin_PresentationOverride(CAMERA_OWNER))
	{
		status = "Another presentation owns the camera; free inspection was preserved.";
		return false;
	}

	m_OwnsCamera = true;
	m_InspectionFreeCamera = false;

	const auto& phase = m_Looping ? m_Scene->loop : m_Scene->intro;
	const float sampleMs = (std::min)(static_cast<float>(phase.SourceTimeMs(m_ElapsedMs)),
									  std::nextafter(static_cast<float>(phase.durationMs), 0.f));

	if (!Sample_Camera(phase, sampleMs))
	{
		status = m_Status;
		camera->End_PresentationOverride(CAMERA_OWNER);
		camera->Set_FollowEnabled(false);
		m_OwnsCamera = false;
		m_InspectionFreeCamera = true;
		return false;
	}

	camera->Set_FollowEnabled(true);
	status = "Movie camera resumed at the current playback time.";

	return true;
}

bool CClassSelectionPresentation::Seek(const string& classId, const bool loop, const double wallMs)
{
	const auto scene = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&classId](const auto& value)
		{
			return value.classId == classId;
		});

	// 판단 1. wallMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (scene == m_Scenes.end() || !std::isfinite(wallMs) || wallMs < 0. ||
		wallMs > (loop ? scene->loop : scene->intro).WallDurationMs())
	{
		m_Status = "Class selection seek is outside the selected phase.";
		return false;
	}

	// 탐색은 불연속 이동이므로 이 장면의 PSC 이력만 다시 만든다.
	// 정상적인 순방향 카메라 루프는 배우와 이펙트 핸들을 유지한다.
	const double sample = (std::min)(wallMs, std::nextafter((loop ? scene->loop : scene->intro).WallDurationMs(), 0.));
	const auto previousSelection = m_Selection;

	if (m_Selection)
	{
		if (m_Selection->classId != classId || m_Selection->loop != loop)
		{
			m_Selection.reset();
		}
		else
		{
			m_Selection->bounded = false;
		}
	}

	if (!Start_Phase(*scene, loop, sample, 0u, true, true))
	{
		m_Selection = previousSelection;
		return false;
	}

	m_PlaybackToken = ++g_NextPlaybackToken;
	m_DeferAdvance = true;

	return true;
}

bool CClassSelectionPresentation::Preview_EffectDocument(
	const EFFECT_DOCUMENT_DESC& document, string& status, const vector<string>* drawElementIds)
{
	const auto& scenes = m_Authoring ? m_Authoring->scenes : m_Scenes;
	bool used = false;

	for (const auto& scene : scenes)
	{
		for (const auto* phase : {&scene.intro, &scene.loop})
		{
			for (const auto& effect : phase->effects)
			{
				used |= effect.assetId == document.strEffectAssetId;
			}
		}
	}

	if (!used || !m_Targets.Is_Complete())
	{
		status = "This Effect does not belong to an admitted class-selection Movie.";
		return false;
	}

	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> target;

	// 판단 1. replacements.emplace_back도 target를 사용하므로 먼저 Prepare_WorldPreviewTarget의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!CEffectPresentationService::Prepare_WorldPreviewTarget(
			m_Targets.device,
			m_Targets.context,
			document,
			target,
			status,
			drawElementIds))
	{
		return false;
	}

	vector<pair<EFFECT_WORLD_ROOT_HANDLE, shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>>> replacements;

	for (const auto& [id, active] : m_Effects)
	{
		if (active.assetId == document.strEffectAssetId)
		{
			replacements.emplace_back(active.handle, target);
		}
	}

	if (!CEffectPresentationService::Replace_WorldRootPreviews(replacements, status))
	{
		return false;
	}

	m_EffectPreviews.insert_or_assign(document.strEffectAssetId, std::move(target));

	if (m_Selection && m_Selection->assetId == document.strEffectAssetId)
	{
		m_Selection.reset();
	}

	status =
		"Movie Effect draft applied; character animation and Movie time are preserved. Save Changes persists the Effect.";

	return true;
}

// m_EffectPreviews에 보관한 항목을 비운다.
bool CClassSelectionPresentation::Clear_EffectPreviews(string& status)
{
	// 판단 1. m_Selection의 참조를 해제한다.
	vector<pair<EFFECT_WORLD_ROOT_HANDLE, shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>>> replacements;

	for (const auto& [id, active] : m_Effects)
	{
		if (m_EffectPreviews.contains(active.assetId))
		{
			replacements.emplace_back(active.handle, nullptr);
		}
	}

	if (!CEffectPresentationService::Replace_WorldRootPreviews(replacements, status))
	{
		return false;
	}

	m_EffectPreviews.clear();
	m_Selection.reset();
	status = "Movie Effect preview returned to the latest saved runtime definitions.";

	return true;
}

// 직접 호출 · CLevel_CharacterSelect::Play_ClassCinematicSelection(Level_CharacterSelect.cpp)
bool CClassSelectionPresentation::Play_EffectSelection(
	const string& classId,
	const bool loop,
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& drawElementIds,
	const double startAgeMs,
	const double endAgeMs,
	const bool repeat,
	string& status)
{
	// 판단 1. startAgeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(startAgeMs) || !std::isfinite(endAgeMs) || startAgeMs < 0. || endAgeMs <= startAgeMs)
	{
		status = "Movie element preview needs a finite, positive source-age window.";
		return false;
	}

	const auto scene = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&](const auto& value)
		{
			return value.classId == classId;
		});

	// 판단 2. m_Scenes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (scene == m_Scenes.end())
	{
		status = "The selected Movie is no longer available.";
		return false;
	}

	const auto& phase = loop ? scene->loop : scene->intro;
	const EFFECT_TRACK* track = nullptr;
	const double currentSource = phase.SourceTimeMs(m_ElapsedMs);

	for (const auto& candidate : phase.effects)
	{
		// 판단 3. 이번 순회가 찾는 자산 ID는 full다. candidate.assetId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (candidate.assetId != full.strEffectAssetId)
		{
			continue;
		}

		if (!track)
		{
			track = &candidate;
		}

		if (m_Scene == &*scene && m_Looping == loop && currentSource >= candidate.startMs &&
			currentSource < candidate.endMs)
		{
			track = &candidate;
			break;
		}
	}

	// 판단 4. track의 멤버 startMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!track || track->clockKeys.empty())
	{
		status = "This Effect has no occurrence in the selected Movie phase.";
		return false;
	}

	// 이펙트 경과 시간은 단계의 원본 시간이나 무비 시간과 다른 값이다. 두 시계의 역변환을
	// 사용하고 Loop 단계가 Intro 방출기를 이어받으면 원래 경과 시간을 보존한다.
	double sourceStart = (std::max)(track->startMs, track->PhaseTimeMs(startAgeMs));
	double sourceEnd = (std::min)(track->endMs, track->PhaseTimeMs(endAgeMs));

	if (sourceEnd <= sourceStart)
	{
		// 지속 방출기는 최초 저작 수명보다 오래 재생됐을 수 있다.
		// 나이를 초기화하지 않고 승인된 실제 단계에서 미리 본다.
		if (track->clockKeys.front().sourceMs >= endAgeMs)
		{
			sourceStart = track->startMs;
			sourceEnd = track->endMs;
		}
		else
		{
			status = "The selected elements have no playback interval in this Movie phase.";
			return false;
		}
	}

	EFFECT_SELECTION selection;
	selection.classId = classId;
	selection.assetId = full.strEffectAssetId;
	selection.occurrenceId = track->effectId;
	selection.loop = loop;
	selection.repeat = repeat;
	selection.startMs = phase.MovieTimeMs(sourceStart);
	selection.endMs = phase.MovieTimeMs(sourceEnd);

	if (selection.endMs <= selection.startMs)
	{
		status = "The selected Movie source interval maps to an empty Movie interval.";
		return false;
	}

	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> fullTarget;

	// 판단 5. m_EffectPreviews.insert_or_assign도 full를 사용하므로 먼저 Prepare_SelectionTargets의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Prepare_SelectionTargets(full, selected, drawElementIds, fullTarget, selection.target, status))
	{
		return false;
	}

	const auto previousSelection = m_Selection;
	const auto previousPreviews = m_EffectPreviews;
	const auto* previousScene = m_Scene;
	const auto previousTime = m_ElapsedMs;
	const auto previousCycle = m_LoopCycle;
	const auto previousToken = m_PlaybackToken;
	const bool previousLoop = m_Looping, previousPaused = m_Paused;
	const bool previousCompletedHold = m_CompletedHold;

	m_EffectPreviews.insert_or_assign(full.strEffectAssetId, std::move(fullTarget));
	m_Selection = selection;

	if (!Start_Phase(*scene, loop, selection.startMs, 0u, false, true))
	{
		const auto failure = m_Status;

		m_EffectPreviews = previousPreviews;
		m_Selection = previousSelection;

		if (previousScene &&
			Start_Phase(*previousScene, previousLoop, previousTime, previousCycle, previousPaused, true))
		{
			m_PlaybackToken = previousToken;

			if (previousCompletedHold)
			{
				m_Active->Finish_Sounds();
				Set_Paused(true);
				m_CompletedHold = true;
			}
		}

		status = failure;
		return false;
	}

	m_DeferAdvance = true;
	m_PlaybackToken = ++g_NextPlaybackToken;
	status = m_Status = repeat ? "Movie group preview repeats its selected interval."
							   : "Movie element preview plays once and pauses at its interval end.";

	return true;
}

// 선택한 합성 이펙트 에셋과 재생 대상을 대조하고 현재 시각에서 선택 내용을 미리 본다. 문서 전체 미리보기는 Play All에서 복구한다.
bool CClassSelectionPresentation::Preview_EffectSelection(
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& drawElementIds,
	const double startAgeMs,
	const double endAgeMs,
	string& status)
{
	// 판단 1. m_Selection의 멤버 classId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Selection || m_Selection->assetId != full.strEffectAssetId)
	{
		status = "Play the selected Movie elements before refreshing their isolated preview.";
		return false;
	}

	// 판단 2. startAgeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(startAgeMs) || !std::isfinite(endAgeMs) || startAgeMs < 0. || endAgeMs <= startAgeMs)
	{
		status = "Movie element preview needs a finite, positive source-age window.";
		return false;
	}

	const auto scene = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&](const auto& value)
		{
			return value.classId == m_Selection->classId;
		});

	// 판단 3. m_Scenes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (scene == m_Scenes.end())
	{
		status = "The selected Movie was removed.";
		return false;
	}

	const auto& phase = m_Selection->loop ? scene->loop : scene->intro;
	const auto track = std::find_if(
		phase.effects.begin(),
		phase.effects.end(),
		[&](const auto& value)
		{
			return value.effectId == m_Selection->occurrenceId && value.assetId == full.strEffectAssetId;
		});

	if (track == phase.effects.end())
	{
		status = "The selected Movie occurrence was removed.";
		return false;
	}

	double sourceStart = (std::max)(track->startMs, track->PhaseTimeMs(startAgeMs));
	double sourceEnd = (std::min)(track->endMs, track->PhaseTimeMs(endAgeMs));

	if (sourceEnd <= sourceStart && track->clockKeys.front().sourceMs >= endAgeMs)
	{
		sourceStart = track->startMs;
		sourceEnd = track->endMs;
	}

	const double movieStart = phase.MovieTimeMs(sourceStart), movieEnd = phase.MovieTimeMs(sourceEnd);

	if (movieEnd <= movieStart)
	{
		status = "Edited elements have no interval in this Movie occurrence.";
		return false;
	}

	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> fullTarget, selectedTarget;

	// 판단 4. replacements.emplace_back도 selectedTarget를 사용하므로 먼저 Prepare_SelectionTargets의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Prepare_SelectionTargets(full, selected, drawElementIds, fullTarget, selectedTarget, status))
	{
		return false;
	}

	vector<pair<EFFECT_WORLD_ROOT_HANDLE, shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>>> replacements;

	for (const auto& [id, active] : m_Effects)
	{
		if (active.assetId == full.strEffectAssetId)
		{
			replacements.emplace_back(active.handle, id == m_Selection->occurrenceId ? selectedTarget : fullTarget);
		}
	}

	if (!CEffectPresentationService::Replace_WorldRootPreviews(replacements, status))
	{
		return false;
	}

	m_EffectPreviews.insert_or_assign(full.strEffectAssetId, std::move(fullTarget));
	m_Selection->target = std::move(selectedTarget);
	m_Selection->startMs = movieStart;
	m_Selection->endMs = movieEnd;
	status = "Selected Movie elements updated at the current time. Play All restores the complete draft.";

	return true;
}

// m_Scene 조건을 만족하는 경우 (m_Looping ? m_Scene->loop : m_Scene->intro).WallDurationMs()를 반환한다. 그 밖에는 0.를 반환한다.
double CClassSelectionPresentation::Get_DurationMs() const
{
	return m_Scene ? (m_Looping ? m_Scene->loop : m_Scene->intro).WallDurationMs() : 0.;
}

// m_Scenes에서 classId 값이 classId와 일치하는 항목을 찾는다.
double CClassSelectionPresentation::Get_PhaseDurationMs(const string& classId, bool loop) const
{
	const auto scene = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&classId](const auto& value)
		{
			return value.classId == classId;
		});

	return scene == m_Scenes.end() ? 0. : (loop ? scene->loop : scene->intro).WallDurationMs();
}

// 호출 위치 · CClassSelectionPresentation::Play
bool CClassSelectionPresentation::Start_Phase(
	const SCENE& scene,
	const bool loop,
	const double elapsedMs,
	const uint64_t loopCycle,
	const bool desiredPaused,
	const bool rebuildEffects)
{
	const auto camera = m_Camera.lock();

	// 판단 1. camera의 멤버 Begin_PresentationOverride에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		m_Status = "Class selection camera is unavailable.";
		return false;
	}

	if (!m_InspectionFreeCamera && !camera->Begin_PresentationOverride(CAMERA_OWNER))
	{
		m_Status = "Another presentation owns the camera.";
		return false;
	}

	const bool acquiredCamera = !m_InspectionFreeCamera && !m_OwnsCamera;

	m_OwnsCamera = !m_InspectionFreeCamera;

	const auto& phase = loop ? scene.loop : scene.intro;
	auto staged = std::make_unique<CWorldSequencePlayer>();

	// Movie의 두 phase와 그 의존 Motion만 기존 검증 경로에 입장시킨다.
	// 매 프레임의 Find_Instance/Template이 다른 직업 전체를 반복 순회하지 않으며,
	// Play/Seek/저작 commit 이후에는 최신 정본에서 다시 만들어 오래된 draft를 보관하지 않는다.
	auto roots = scene.intro.instanceIds;
	roots.insert(roots.end(), scene.loop.instanceIds.begin(), scene.loop.instanceIds.end());
	CWorldSequenceDocument playback;

	if (!m_Resources.Get_Document().Build_PlaybackSubset(roots, playback, m_Status) ||
		!staged->Set_Document(playback, m_Targets, m_Status))
	{
		if (acquiredCamera)
		{
			camera->End_PresentationOverride(CAMERA_OWNER);
			m_OwnsCamera = false;
		}

		return false;
	}

	staged->Set_Paused(true);
	staged->Set_ExternalSoundClockRate(static_cast<float>(m_PlaybackRate));
	staged->Set_ExternalSoundTime(
		static_cast<float>(elapsedMs),
		[phaseClock = &phase](float sourceMs)
		{
			return static_cast<float>(phaseClock->MovieTimeMs(sourceMs));
		});

	const float initialSourceMs = (std::min)(static_cast<float>(phase.SourceTimeMs(elapsedMs)),
											 std::nextafter(static_cast<float>(phase.durationMs), 0.f));

	for (const auto& id : phase.instanceIds)
	{
		// 판단 2. m_Active->Stop_All도 m_Targets를 사용하므로 먼저 Prepare_InstanceResources의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!m_Resources.Prepare_InstanceResources(id, m_Targets) || !staged->Play(id, m_Targets) ||
			!staged->Seek_InstanceToMs(id, initialSourceMs, m_Targets))
		{
			m_Status = "Class selection start failed for " + id + ": " + staged->Get_Status() +
					   "; preparation: " + m_Resources.Get_Status();
			staged->Stop_All(m_Targets, true);

			if (acquiredCamera)
			{
				camera->End_PresentationOverride(CAMERA_OWNER);
				m_OwnsCamera = false;
			}

			return false;
		}
	}

	if (rebuildEffects || !loop || m_Scene != &scene)
	{
		Stop_Effects();
	}

	if (m_Active)
	{
		m_Active->Stop_All(m_Targets, true);
	}

	m_Active = std::move(staged);

	if (m_Selection && (m_Selection->classId != scene.classId || m_Selection->loop != loop))
	{
		m_Selection.reset();
	}

	m_Scene = &scene;
	m_Looping = loop;
	m_ElapsedMs = elapsedMs;
	m_LoopCycle = loopCycle;
	m_CompletedHold = false;

	// 추적을 활성화하기 전에 카메라 점유를 획득한다. 무비 진입이나 검사
	// 모드 복귀 중 추적 카메라가 복제 플레이어로 한 번 튀는 것을 막는다.
	const bool previousFollow = camera->Is_FollowRequested();

	if (!m_InspectionFreeCamera)
	{
		camera->Set_FollowEnabled(true);
	}

	if (!Sample_Frame())
	{
		Fail(m_Status);
		camera->Set_FollowEnabled(previousFollow);
		return false;
	}

	Set_Paused(desiredPaused);
	m_Status = loop ? "Class selection cinematic looping." : "Class selection cinematic intro.";

	return true;
}

// F6 요청은 Camera_Free가 이미 소비했다. 모드 변경만 무비 시점에 반영한다.
void CClassSelectionPresentation::Update_InspectionCameraMode()
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto camera = m_Camera.lock(); camera)
	{
		const bool requestedFree = !camera->Is_FollowRequested();

		if (m_InspectionFreeCamera != requestedFree)
		{
			string cameraStatus;

			if (!Set_InspectionFreeCamera(requestedFree, cameraStatus))
			{
				m_Status = cameraStatus;
			}
		}
	}
}

void CClassSelectionPresentation::On_SelectionPlaybackEnd()
{
	// 판단 1. 제한된 선택 구간은 반복하거나 마지막 유효 시각에서 일시 정지한다.
	if (m_Selection->repeat)
	{
		const double next = m_Selection->startMs +
							std::fmod(m_ElapsedMs - m_Selection->startMs, m_Selection->endMs - m_Selection->startMs);

		if (!Start_Phase(*m_Scene, m_Looping, next, 0u, false, true))
		{
			Fail(m_Status);
		}
	}
	else
	{
		m_ElapsedMs = (std::max)(m_Selection->startMs, m_Selection->endMs - .1);

		if (!Sample_Frame())
		{
			Fail(m_Status);
		}
		else
		{
			Set_Paused(true);
		}
	}
}

// Intro가 끝난 뒤의 초과 시간은 Loop로 넘긴다.
// 호출 위치 · CClassSelectionPresentation::Update
void CClassSelectionPresentation::On_PhasePlaybackEnd(const PHASE& phase, const uint32_t holdSourceEndMs)
{
	// 판단 1. 반복 없는 무비는 마지막 소스 프레임과 조명을 유지한다.
	if (!m_Scene->repeatMovie)
	{
		// 카메라 컷과 월드 구간의 끝은 다음 구간에 속한다. 무비 시간으로
		// 역변환하기 전 바로 앞의 float 원본 샘플을 골라 double
		// 오차가 Sample_Frame에서 다음 카메라로 반올림되지 않게 한다.
		const float heldSourceMs = std::nextafter(static_cast<float>(holdSourceEndMs), 0.f);

		m_ElapsedMs = phase.MovieTimeMs(heldSourceMs);

		if (!Sample_Frame())
		{
			Fail(m_Status);
			return;
		}

		m_Active->Finish_Sounds();
		Set_Paused(true);
		m_CompletedHold = true;
		m_Status = "Movie complete - holding last frame. Play All replays.";
		return;
	}

	const double overflow = m_ElapsedMs - phase.WallDurationMs();
	const double loopDuration = m_Scene->loop.WallDurationMs();
	const uint64_t cycles =
		(m_Looping ? m_LoopCycle + 1u : 0u) + static_cast<uint64_t>(std::floor(overflow / loopDuration));
	const double remainder = std::fmod(overflow, loopDuration);

	if (m_Looping)
	{
		m_LoopCycle = cycles;
		m_ElapsedMs = remainder;

		if (!Sample_Frame())
		{
			Fail(m_Status);
		}
	}
	else if (!Start_Phase(*m_Scene, true, remainder, cycles, m_Paused))
	{
		Fail(m_Status);
	}
}

// 활성 장면과 현재 카메라를 확인한 뒤 해당 시각의 연출 프레임을 표본화한다.
bool CClassSelectionPresentation::Sample_Frame()
{
	// Engine::CProfilerScope movieScope(Engine::CGameInstance::Get().Get_Profiler(), "ClassMovie.SampleFrame");
	// 판단 1. m_Active의 멤버 Set_ExternalSoundClockRate에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Active || !m_Scene)
	{
		return false;
	}

	const auto camera = m_Camera.lock();

	if (!camera)
	{
		m_Status = "Class selection camera was released.";
		return false;
	}

	const auto& phase = m_Looping ? m_Scene->loop : m_Scene->intro;
	const float sampleMs = (std::min)(static_cast<float>(phase.SourceTimeMs(m_ElapsedMs)),
									  std::nextafter(static_cast<float>(phase.durationMs), 0.f));

	m_Active->Set_ExternalSoundClockRate(static_cast<float>(m_PlaybackRate));
	m_Active->Set_ExternalSoundTime(
		static_cast<float>(m_ElapsedMs),
		[phaseClock = &phase](float sourceMs)
		{
			return static_cast<float>(phaseClock->MovieTimeMs(sourceMs));
		});
	{
		// Engine::CProfilerScope worldScope(Engine::CGameInstance::Get().Get_Profiler(), "ClassMovie.SampleWorld");
		for (const auto& id : phase.instanceIds)
		{
			if (!m_Active->Seek_InstanceToMs(id, static_cast<float>(sampleMs), m_Targets, false))
			{
				m_Status = "Class selection world sample failed: " + id + "; " + m_Active->Get_Status();
				return false;
			}
		}
	}
	const bool sampled =
		Sample_Camera(phase, sampleMs) && Sample_MaterialsAndLights(phase, sampleMs) && Sample_Effects(phase, sampleMs);

	if (sampled)
	{
		// Engine::CProfilerScope inspectionScope(Engine::CGameInstance::Get().Get_Profiler(), "ClassMovie.ApplyInspection");
		Apply_WorldInspection();
	}

	return sampled;
}

// 호출 위치 · CClassSelectionPresentation::Set_InspectionFreeCamera
// camera->Apply_PresentationPoseWithUp에 CAMERA_OWNER, pose.vEye, pose.vLookAt를 인자로 전달한다.
bool CClassSelectionPresentation::Sample_Camera(const PHASE& phase, const float sampleMs)
{
	const auto camera = m_Camera.lock();

	// 판단 1. camera의 멤버 Get_AspectRatio에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		m_Status = "Class selection camera was released.";
		return false;
	}

	const uint32_t timeMs = static_cast<uint32_t>(sampleMs);
	const auto row = std::find_if(
		phase.cameras.begin(),
		phase.cameras.end(),
		[timeMs](const EFFECT_CAMERA_ROW& value)
		{
			return timeMs >= value.startMs && timeMs < value.startMs + value.cue.iDurationMs;
		});
	float4x4_t identity;

	XMStoreFloat4x4(&identity, XMMatrixIdentity());
	VALTAN_CINEMATIC_CAMERA_POSE pose;
	float3_t up{};

	if (row == phase.cameras.end() ||
		!CEffectRecoveryCamera::Sample(*row, timeMs, identity, camera->Get_AspectRatio(), pose, up, m_Status))
	{
		return false;
	}

	if (!m_InspectionFreeCamera &&
		!camera->Apply_PresentationPoseWithUp(CAMERA_OWNER, pose.vEye, pose.vLookAt, up, pose.fFovYDegrees))
	{
		m_Status = "Class selection camera ownership was lost.";
		return false;
	}

	m_CameraSample = {true, row->id, m_ElapsedMs, static_cast<double>(timeMs), camera->Get_AspectRatio(), pose, up};

	return true;
}

// 호출 위치 · CClassSelectionPresentation::Sample_Frame
// m_Active->Set_ObjectMaterialConstants에 track.instanceId, track.slotId, track.materialName를 인자로 전달한다.
bool CClassSelectionPresentation::Sample_MaterialsAndLights(const PHASE& phase, const float sampleMs)
{
	// Engine::CProfilerScope materialsScope(Engine::CGameInstance::Get().Get_Profiler(), "ClassMovie.SampleMaterialsLights");
	const auto interval = [sampleMs](const auto& keys, float& fraction)
	{
		auto right = std::upper_bound(
			keys.begin(),
			keys.end(),
			sampleMs,
			[](float time, const auto& key)
			{
				return time < key.timeMs;
			});

		// 판단 1. keys의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 right에 keys.end() - 1 값을 저장한다.
		if (right == keys.end())
		{
			right = keys.end() - 1;
		}

		const auto left = right == keys.begin() ? right : right - 1;
		fraction = right == left ? 0.f : (sampleMs - left->timeMs) / (right->timeMs - left->timeMs);
		return pair(left, right);
	};

	for (const auto& track : phase.materialTracks)
	{
		auto values = track.parameters;

		for (const auto& curve : track.curves)
		{
			float f = 0.f;
			const auto [left, right] = interval(curve.keys, f);
			auto& value = values.at(curve.parameter);

			for (size_t i = 0u; i < value.size(); ++i)
			{
				value[i] = left->value[i] + (right->value[i] - left->value[i]) * f;
			}
		}

		Engine::MODEL_SOURCE_CHARACTER_PARAMETERS native;

		if (!SourceCharacterMaterial::Configure(track.family, values, native) ||
			!m_Active->Set_ObjectMaterialConstants(track.instanceId, track.slotId, track.materialName, native))
		{
			m_Status =
				"Class selection material sampling failed: " + track.materialName + "; " + m_Active->Get_Status();
			return false;
		}
	}

	if (!m_LightFrame)
	{
		m_LightFrame = std::make_shared<CClassSelectionLightFrame>();
	}

	vector<Engine::LIGHT_DESC> lights;

	// 판단 2. lights에 넣을 값은 phase.lights의 각 항목에서 가져온다.
	for (const auto& track : phase.lights)
	{
		float f = 0.f;
		const auto [left, right] = interval(track.keys, f);

		if (!left->enabled)
		{
			continue;
		}

		const auto lerp = [f](float a, float b)
		{
			return a + (b - a) * f;
		};
		EFFECT_EVALUATED_LIGHT evaluated;
		evaluated.vWorldPosition = {
			lerp(left->position.x, right->position.x),
			lerp(left->position.y, right->position.y),
			lerp(left->position.z, right->position.z)};
		evaluated.vColor = {
			lerp(left->color.x, right->color.x),
			lerp(left->color.y, right->color.y),
			lerp(left->color.z, right->color.z),
			1.f};
		evaluated.vAmbient = {0.f, 0.f, 0.f, 0.f};
		evaluated.fIntensity = lerp(left->brightness, right->brightness);
		evaluated.fRange = lerp(left->radiusMeters, right->radiusMeters);
		evaluated.fFalloffExponent = track.falloffExponent;

		if (evaluated.fIntensity == 0.f)
		{
			continue;
		}

		Engine::LIGHT_DESC light;

		// 판단 2-1. lights.push_back도 light를 사용하므로 먼저 Try_BuildEffectPointLightDesc의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!Try_BuildEffectPointLightDesc(evaluated, light))
		{
			m_Status = "Class selection point light mapping failed: " + track.lightId;
			return false;
		}

		lights.push_back(light);
	}

	m_LightFrame->lights = std::move(lights);

	if (!m_LightFrame->lights.empty() && FAILED(Engine::CPresentation_Manager::Get().Add_FrameProvider(m_LightFrame)))
	{
		m_Status = "Class selection light submission failed.";
		return false;
	}

	return true;
}

// 호출 위치 · CClassSelectionPresentation::Sample_Frame
bool CClassSelectionPresentation::Sample_Effects(const PHASE& phase, const float sampleMs)
{
	// Engine::CProfilerScope movieScope(Engine::CGameInstance::Get().Get_Profiler(), "ClassMovie.SampleEffects");
	set<string> visible;

	for (const auto& track : phase.effects)
	{
		// 판단 1. 이번 순회의 ID 기준은 m_Scene이다. m_Selection->classId 값이 다르면 이 항목을 건너뛴다.
		if (m_Selection && (m_Selection->classId != m_Scene->classId || m_Selection->loop != m_Looping ||
							m_Selection->occurrenceId != track.effectId))
		{
			continue;
		}

		if (sampleMs < track.startMs || sampleMs >= track.endMs)
		{
			continue;
		}

		visible.insert(track.effectId);

		const double ageOffset = m_Looping ? m_LoopCycle * track.loopAgeDeltaMs : 0.;
		const auto currentRoot = track.RootWorldAt(sampleMs);
		const auto currentParameters = track.ParametersAt(sampleMs);
		const EFFECT_TRACK* intro = nullptr;

		if (m_Looping)
		{
			const auto found = std::find_if(
				m_Scene->intro.effects.begin(),
				m_Scene->intro.effects.end(),
				[&track](const auto& value)
				{
					return value.effectId == track.effectId && value.assetId == track.assetId;
				});

			if (found != m_Scene->intro.effects.end())
			{
				intro = &*found;
			}
		}

		const float age = static_cast<float>((ageOffset + track.SourceTimeMs(sampleMs)) * .001);

		// 지속 occurrence는 Stop에서 끝낸다. 다음 주기 전체에 해당하는 여유를 두어
		// float 반올림 때문에 카메라 경계에서 Lifetime=0 발사가 끊기지 않게 한다.
		const float end =
			track.sourceLoopEndMs > 0.
				? static_cast<float>(
					  (ageOffset + track.sourceLoopEndMs +
					   (std::max)(1000., track.clockKeys.back().sourceMs - track.clockKeys.front().sourceMs)) *
					  .001)
				: 0.f;
		auto active = m_Effects.find(track.effectId);

		if (active != m_Effects.end() && active->second.assetId != track.assetId)
		{
			m_Status = "Class selection Effect identity changed across phases: " + track.effectId;
			return false;
		}

		// 판단 2. m_Effects의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 desc.iLevelIndex에 m_Targets.levelIndex 값을 저장한다.
		if (active == m_Effects.end())
		{
			EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
			desc.iLevelIndex = m_Targets.levelIndex;
			desc.strPlacementId = m_Scene->sceneId + "." + track.effectId;
			desc.strEffectAssetId = track.assetId;
			desc.RootWorld = currentRoot;
			desc.fInitialSampleTimeSeconds = age;
			desc.bExternallySampled = true;
			desc.fSourceLoopEndSeconds = end;

			if (m_Selection && m_Selection->occurrenceId == track.effectId)
			{
				desc.pAuthoringPreview = m_Selection->target;
			}
			else if (const auto preview = m_EffectPreviews.find(track.assetId); preview != m_EffectPreviews.end())
			{
				desc.pAuthoringPreview = preview->second;
			}

			ACTIVE_EFFECT value;
			value.assetId = track.assetId;

			if (!CEffectPresentationService::Spawn_LevelPlacement(desc, value.handle, m_Status))
			{
				return false;
			}

			active = m_Effects.emplace(track.effectId, std::move(value)).first;
		}
		else if (
			end > 0.f &&
			!CEffectPresentationService::Set_WorldRootSourceLoopEndSeconds(active->second.handle, end, m_Status))
		{
			return false;
		}

		const bool resetEpoch = m_Looping && track.loopAgeDeltaMs == 0. &&
								track.clockKeys.back().sourceMs > track.clockKeys.front().sourceMs;
		const bool carryIntro =
			intro && std::abs(intro->clockKeys.back().sourceMs - track.clockKeys.front().sourceMs) <= 0.001;
		const bool rebuildHistory =
			m_Looping && ((!active->second.sampledInLoop && (!carryIntro || (resetEpoch && m_LoopCycle != 0u))) ||
						  (resetEpoch && active->second.sampledInLoop && active->second.loopCycle != m_LoopCycle));
		const auto provider = [track = &track, intro, loop = m_Looping, cycle = m_LoopCycle](
								  float particleAge,
								  EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& out,
								  string& error)
		{
			const double ageMs = static_cast<double>(particleAge) * 1000.;
			double historyMs = track->PhaseTimeMs(ageMs);
			const auto& history = loop ? track->HistoryTrackAt(ageMs, intro, cycle, historyMs) : *track;
			out.RootWorld = history.RootWorldAt(historyMs);
			out.ParticleParameters = history.ParametersAt(historyMs);
			out.SourceAnchorWorlds.clear();
			error.clear();
			return true;
		};

		if (!CEffectPresentationService::Update_WorldRoot(active->second.handle, currentRoot) ||
			!CEffectPresentationService::Seek_WorldRoot(
				active->second.handle,
				age,
				provider,
				rebuildHistory,
				0.f,
				&currentRoot,
				&currentParameters))
		{
			m_Status = "Class selection Effect sampling failed: " + track.effectId;
			return false;
		}

		active->second.sampledInLoop = m_Looping;
		active->second.loopCycle = m_LoopCycle;
	}

	// 판단 3. m_Effects에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_Effects.begin(); it != m_Effects.end();)
	{
		if (visible.contains(it->first))
		{
			++it;
			continue;
		}

		CEffectPresentationService::Stop_WorldRoot(it->second.handle);
		it = m_Effects.erase(it);
	}

	return true;
}

// m_Effects에 보관한 항목을 비운다.
void CClassSelectionPresentation::Stop_Effects()
{
	for (const auto& [id, effect] : m_Effects)
	{
		CEffectPresentationService::Stop_WorldRoot(effect.handle);
	}

	m_Effects.clear();
}

bool CClassSelectionPresentation::Prepare_SelectionTargets(
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& drawElementIds,
	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>& fullTarget,
	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>& selectedTarget,
	string& status)
{
	// 판단 1. selected.Elements의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
	if (full.strEffectAssetId != selected.strEffectAssetId || selected.Elements.empty() || drawElementIds.empty() ||
		std::any_of(
			selected.Elements.begin(),
			selected.Elements.end(),
			[&](const auto& element)
			{
				return std::none_of(
					full.Elements.begin(),
					full.Elements.end(),
					[&](const auto& source)
					{
						return source.strElementId == element.strElementId;
					});
			}))
	{
		status = "Movie selection must refer to elements of the same complete Effect draft.";
		return false;
	}

	bool used = false;

	for (const auto& scene : m_Scenes)
	{
		for (const auto* phase : {&scene.intro, &scene.loop})
		{
			for (const auto& effect : phase->effects)
			{
				used |= effect.assetId == full.strEffectAssetId;
			}
		}
	}

	if (!used || !m_Targets.Is_Complete())
	{
		status = "Movie selection has no admitted Effect owner.";
		return false;
	}

	return CEffectPresentationService::Prepare_WorldPreviewTarget(
			   m_Targets.device,
			   m_Targets.context,
			   full,
			   fullTarget,
			   status) &&
		   CEffectPresentationService::Prepare_WorldPreviewTarget(
			   m_Targets.device,
			   m_Targets.context,
			   selected,
			   selectedTarget,
			   status,
			   &drawElementIds);
}

// 실패 이유를 별도 보관하고 재생을 정지한 뒤 그 이유를 상태와 디버그 출력에 남긴다.
void CClassSelectionPresentation::Fail(const string& reason)
{
	const auto retained = reason;

	Stop();
	m_Status = retained;
	OutputDebugStringA(("[ClassSelectionPresentation] " + m_Status + "\n").c_str());
}

bool CClassSelectionPresentation::Initialize(
	const string& areaId, const CWorldSequencePlayer::TARGET_SET& targets, const shared_ptr<CCamera_Free>& camera)
{
	// Level은 실패해도 입장을 유지한다. 어떤 준비 단계가 거절됐는지 원인을 상태에 남긴다.
	const auto reject = [this, &areaId](const char* stage, const string& reason)
	{
		m_Status = "Class selection preparation [area=" + areaId + ", stage=" + stage + "]: " + reason;
		return false;
	};

	if (Is_Active())
	{
		return reject("state", "Stop the class selection cinematic before reloading it.");
	}

	if (!targets.Is_Complete() || !camera)
	{
		return reject("targets", "Class selection cinematic targets are unavailable.");
	}

	vector<SCENE> scenes;

	if (!CMovieDataParser::Load(CProjectDataRoot::Resolve(MOVIE_MANIFEST), areaId, scenes, m_Status))
	{
		return reject("manifest", m_Status);
	}

	if (!m_Resources.Load_PreparedArea(areaId, targets))
	{
		return reject("prepared-world", m_Resources.Get_Status());
	}

	const CWorldSequenceDocument& document = m_Resources.Get_Document();

	if (!Validate_WorldExclusions(scenes, document, m_Status))
	{
		return reject("world-exclusions", m_Status);
	}

	for (const SCENE& scene : scenes)
	{
		for (const PHASE* phase : {&scene.intro, &scene.loop})
		{
			for (const string& id : phase->instanceIds)
			{
				const WORLD_SEQUENCE_INSTANCE* instance = document.Find_Instance(id);
				const WORLD_SEQUENCE_TEMPLATE* sequence =
					instance ? document.Find_Template(instance->templateId) : nullptr;

				if (!instance || !instance->enabled || !sequence || instance->startDelayMs != 0u ||
					instance->playbackSpeed != 1.f || sequence->durationMs != phase->durationMs ||
					instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
				{
					return reject(
						"phase-contract",
						"class=" + scene.classId + ", phase=" + (phase == &scene.intro ? "intro" : "loop") +
							", instance=" + id + ": Class selection phase does not match its admitted world sequence.");
				}
			}
		}
	}

	CGameInstance& game = CGameInstance::Get();

	if (FAILED(game.Add_Prototype(
			targets.levelIndex,
			CWorldSequenceObject::PROTOTYPE_TAG,
			CWorldSequenceObject::Create(targets.device, targets.context))))
	{
		return reject("world-prototype", "Cannot prepare the class selection WorldSequence prototype.");
	}

	// 판단 1. Intro에서 Loop로 바뀔 때 양쪽 배우가 잠시 공존하므로 기존 두 벌 준비를 유지.
	// 한 배우라도 실패하면 등록을 완료하지 않고 class/phase/instance와 하위 오류를 함께 전달.
	for (const SCENE& scene : scenes)
	{
		for (const PHASE* phase : {&scene.intro, &scene.loop})
		{
			for (const string& id : phase->instanceIds)
			{
				if (!m_Resources.Prewarm_ObjectInstances(id, 2u, targets))
				{
					return reject(
						"world-object-prewarm",
						"class=" + scene.classId + ", phase=" + (phase == &scene.intro ? "intro" : "loop") +
							", instance=" + id + ": " + m_Resources.Get_Status());
				}
			}
		}
	}

	m_Targets = targets;
	m_Targets.objectPreparationOwner = &m_Resources;
	m_Camera = camera;
	m_Scenes = std::move(scenes);
	m_Status = "Class selection cinematics ready.";

	return true;
}
NS_END
