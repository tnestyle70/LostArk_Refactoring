// 캐릭터 선택 Movie의 월드 오브젝트 조회·선택·피킹·표시 제어와 자유 카메라 검사를 처리한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "ClassSelectionPresentation.h"
#include "Camera_Free.h"
#include "GameInstance.h"
#include "Model.h"
#include "WorldSequenceObject.h"
#include "UIInputRouter.h"

NS_BEGIN(Client)
// 대표 호출 위치 · CClassSelectionPresentation::Get_WorldInspection (object에 item.objectId 전달)
// 장면의 제외된 월드 오브젝트 ID 목록에 요청 ID가 있는지 확인한다.
static bool Excluded(const CClassSelectionPresentation::SCENE& scene, const string& object)
{
	return std::find(scene.excludedWorldObjectIds.begin(), scene.excludedWorldObjectIds.end(), object) !=
		   scene.excludedWorldObjectIds.end();
}

// 호출 위치 · CClassSelectionPresentation::Inspect_World
CLASS_MOVIE_INSPECTION_STATE CClassSelectionPresentation::Get_WorldInspection(
	const string& classId, const bool loop, const bool includeRuntimeDetails) const
{
	CLASS_MOVIE_INSPECTION_STATE state;
	state.classId = classId;
	state.loop = loop;
	state.dirty = Has_AuthoringChanges();
	state.active = m_Active && m_Scene && m_Scene->classId == classId;
	state.freeCamera = state.active && Is_InspectionFreeCamera();

	const bool current = classId == m_InspectionClass;
	state.pickArmed = current && m_InspectionPickArmed;
	state.showBackground = !current || m_InspectionShowBackground;
	state.showEffects = !current || m_InspectionShowEffects;
	state.status = current ? m_InspectionStatus : string{};
	state.pickedMesh = current ? m_InspectionPickedMesh : UINT32_MAX;
	state.selectionGeneration = current ? m_InspectionSelectionGeneration : 0u;

	if (state.active)
	{
		state.movieMs = m_ElapsedMs;
		state.sourceMs = Get_SourceClockMs();
	}

	if (const auto* camera = CGameInstance::Get().Get_CamPosition())
	{
		state.cameraPosition = {camera->x, camera->y, camera->z};
	}

	const auto& scenes = m_Authoring ? m_Authoring->scenes : m_Scenes;
	const auto scene = std::find_if(
		scenes.begin(),
		scenes.end(),
		[&](const auto& value)
		{
			return value.classId == classId;
		});

	// 판단 1. scenes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 state를 반환한다.
	if (scene == scenes.end())
	{
		return state;
	}

	const auto& phase = loop ? scene->loop : scene->intro;
	const auto& document = m_Authoring ? m_Authoring->document : m_Resources.Get_Document();
	vector<CWorldSequencePlayer::OBJECT_INSPECTION_SAMPLE> samples;

	// Timeline은 pose/mesh/material을 표시하지 않는다. 최신 flags는 아래에서 항상 읽되 불필요한 actor 순회는 시작하지 않는다.
	if (includeRuntimeDetails && state.active && loop == m_Looping)
	{
		m_Active->Collect_ObjectInspectionSamples(samples);
	}

	// 조회 한 번의 표본만 색인한다. 영속 캐시가 아니므로 재생·seek·저작 교체의 pose를 그대로 읽는다.
	// 같은 slot의 여러 emission은 수집 순서를 유지해 기존 가시성 OR와 마지막 위치 표시를 보존한다.
	unordered_map<string, vector<const CWorldSequencePlayer::OBJECT_INSPECTION_SAMPLE*>> samplesByItem;
	samplesByItem.reserve(samples.size());

	for (const auto& sample : samples)
	{
		if (sample.object)
		{
			samplesByItem[CLASS_MOVIE_TIMELINE::Make_ModelBoxId(sample.instanceId, sample.slotId)].push_back(&sample);
		}
	}

	// 판단 2. 순회 중 조건을 만족한 항목은 value.slotId == track.slotId로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 state이다.
	for (const auto& instanceId : phase.instanceIds)
	{
		const auto* instance = document.Find_Instance(instanceId);
		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		// 판단 2-1. sequence의 멤버 tracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!sequence)
		{
			continue;
		}

		// 판단 2-2. item.materials에 넣을 값은 sequence->tracks의 각 항목에서 가져온다.
		for (const auto& track : sequence->tracks)
		{
			const auto binding = std::find_if(
				instance->bindings.begin(),
				instance->bindings.end(),
				[&](const auto& value)
				{
					return value.slotId == track.slotId;
				});
			const auto* resource =
				binding == instance->bindings.end() ? nullptr : document.Find_ObjectResource(binding->targetId);

			// 판단 2-2-1. resource의 멤버 objectId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!resource)
			{
				continue;
			}

			CLASS_MOVIE_WORLD_ITEM item;
			item.id = CLASS_MOVIE_TIMELINE::Make_ModelBoxId(instanceId, track.slotId);
			item.objectId = resource->objectId;
			item.label = resource->displayName;

			if (includeRuntimeDetails)
			{
				item.instanceId = instanceId;
				item.slotId = track.slotId;
				item.modelAssetId = resource->modelAssetId;
			}

			item.excluded = Excluded(*scene, item.objectId);
			item.selected =
				current && instanceId == m_InspectionSelectedInstance && track.slotId == m_InspectionSelectedSlot;
			item.solo = current && item.objectId == m_InspectionSoloObject;
			item.muted = current && m_InspectionMutedObjects.contains(item.objectId);

			if (item.selected)
			{
				state.selectedId = item.id;
			}

			const auto sampled = samplesByItem.find(item.id);

			// 판단 2-2-2. sampled가 samplesByItem의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (sampled != samplesByItem.end())
			{
				for (const auto* sample : sampled->second)
				{
					item.sampled = true;
					item.authoredVisible |= sample->object->Is_Visible();
					item.drawn |= sample->object->Is_Visible() && sample->object->Is_InspectionDrawEnabled();

					const auto& world = sample->object->Get_SampledWorld();
					item.position = {world._41, world._42, world._43};

					if (const auto& model = sample->object->Get_Model())
					{
						item.meshCount = model->Get_NumMeshes();

						if (item.materials.empty())
						{
							for (uint32_t mesh = 0; mesh < item.meshCount; ++mesh)
							{
								item.materials.push_back(std::to_string(mesh) + ": " + model->Get_MaterialName(mesh));
							}
						}
					}
				}
			}

			state.items.push_back(std::move(item));
		}
	}

	return state;
}

// Sequencer의 선택 동기화와 카메라 상태 조회는 전체 모델 목록을 만들지 않는다.
// 현재 phase의 stable instance/slot ID만 다시 찾아 저작 교체·Intro/Loop 전환에도 오래된 행을 돌려주지 않는다.
// 직접 호출 · CDevTool_Manager::Open_ClassMovieBackground(ClassMovieAuthoring.cpp)
CLASS_MOVIE_INSPECTION_SELECTION CClassSelectionPresentation::Get_WorldInspectionSelection(
	const string& classId, const bool loop) const
{
	CLASS_MOVIE_INSPECTION_SELECTION state;
	state.active = m_Active && m_Scene && m_Scene->classId == classId;
	state.freeCamera = state.active && Is_InspectionFreeCamera();

	if (classId != m_InspectionClass)
	{
		return state;
	}

	state.pickArmed = m_InspectionPickArmed;
	state.selectionGeneration = m_InspectionSelectionGeneration;

	if (m_InspectionSelectedInstance.empty())
	{
		return state;
	}

	const auto& scenes = m_Authoring ? m_Authoring->scenes : m_Scenes;
	const auto scene = std::find_if(
		scenes.begin(),
		scenes.end(),
		[&](const auto& value)
		{
			return value.classId == classId;
		});

	// 판단 1. scenes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 state를 반환한다.
	if (scene == scenes.end())
	{
		return state;
	}

	const auto& phase = loop ? scene->loop : scene->intro;
	const auto& document = m_Authoring ? m_Authoring->document : m_Resources.Get_Document();

	if (std::find(phase.instanceIds.begin(), phase.instanceIds.end(), m_InspectionSelectedInstance) ==
		phase.instanceIds.end())
	{
		return state;
	}

	const auto* instance = document.Find_Instance(m_InspectionSelectedInstance);
	const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

	// 판단 2. sequence의 멤버 tracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!sequence)
	{
		return state;
	}

	const auto binding = std::find_if(
		instance->bindings.begin(),
		instance->bindings.end(),
		[&](const auto& value)
		{
			return value.slotId == m_InspectionSelectedSlot;
		});

	if (binding != instance->bindings.end() && document.Find_ObjectResource(binding->targetId) &&
		std::any_of(
			sequence->tracks.begin(),
			sequence->tracks.end(),
			[&](const auto& track)
			{
				return track.slotId == m_InspectionSelectedSlot;
			}))
	{
		state.selectedId =
			CLASS_MOVIE_TIMELINE::Make_ModelBoxId(m_InspectionSelectedInstance, m_InspectionSelectedSlot);
	}

	return state;
}

// 호출 위치 · CClassSelectionPresentation::Pick_WorldInspection
// Has_Class(classId) 검사를 통과하지 못한 경우 false를 반환한다. command.enabled 값을 m_InspectionShowBackground에 대응시켜 기록한다.
bool CClassSelectionPresentation::Inspect_World(
	const string& classId, const bool loop, const CLASS_MOVIE_INSPECTION_COMMAND& command, string& status)
{
	const auto state = Get_WorldInspection(classId, loop);

	if (!Has_Class(classId))
	{
		status = "This Movie is not available.";
		return false;
	}

	using Action = CLASS_MOVIE_INSPECTION_ACTION;

	if (command.action == Action::SAVE)
	{
		return Save_Authoring(status, false);
	}

	if (command.action == Action::RELOAD)
	{
		return Reload_Authoring(status);
	}

	const bool needsItem = command.action == Action::SELECT || command.action == Action::SOLO ||
						   command.action == Action::MUTE || command.action == Action::EXCLUDE ||
						   command.action == Action::FOCUS;
	const auto item = std::find_if(
		state.items.begin(),
		state.items.end(),
		[&](const auto& value)
		{
			return value.id == command.itemId;
		});

	if (needsItem && item == state.items.end())
	{
		status = "The WORLD item changed. Refresh the Movie list; the current preview was preserved.";
		return false;
	}

	// 판단 1. Action::EXCLUDE 상태에 들어온 경우의 동작은 Set_WorldExcluded 호출로 처리한다.
	if (command.action == Action::EXCLUDE)
	{
		const bool changed = Set_WorldExcluded(classId, item->objectId, command.enabled, status);

		if (changed)
		{
			m_InspectionStatus = status;
		}

		return changed;
	}

	if (command.action == Action::FREE_CAMERA || command.action == Action::PICK_IN_SCENE ||
		command.action == Action::FOCUS)
	{
		if (!state.active)
		{
			status = "Play or seek this Movie before inspecting its live camera.";
			return false;
		}

		if (command.action == Action::FOCUS && !item->sampled)
		{
			status = "The selected item has no pose in the playing phase. Seek that phase first.";
			return false;
		}

		if (!(command.action == Action::PICK_IN_SCENE && !command.enabled) &&
			!Set_InspectionFreeCamera(command.action == Action::FREE_CAMERA ? command.enabled : true, status))
		{
			return false;
		}
	}

	if (m_InspectionClass != classId)
	{
		m_InspectionClass = classId;
		m_InspectionSelectedInstance.clear();
		m_InspectionSelectedSlot.clear();
		m_InspectionSoloObject.clear();
		m_InspectionMutedObjects.clear();
		m_InspectionPickedMesh = UINT32_MAX;
		m_InspectionShowBackground = m_InspectionShowEffects = true;
		m_InspectionPickArmed = false;
	}

	switch (command.action)
	{
	case Action::SELECT:
		m_InspectionPickedMesh = UINT32_MAX;
		break;
	case Action::SOLO:
		m_InspectionSoloObject = command.enabled ? item->objectId : string{};
		break;
	case Action::MUTE:
		if (command.enabled)
		{
			m_InspectionMutedObjects.insert(item->objectId);
		}
		else
		{
			m_InspectionMutedObjects.erase(item->objectId);
		}
		break;
	case Action::CLEAR_PREVIEW:
		m_InspectionSoloObject.clear();
		m_InspectionMutedObjects.clear();
		m_InspectionShowBackground = m_InspectionShowEffects = true;
		m_InspectionPickArmed = false;
		break;
	case Action::BACKGROUND:
		m_InspectionShowBackground = command.enabled;
		break;
	case Action::EFFECTS:
		m_InspectionShowEffects = command.enabled;
		break;
	case Action::FREE_CAMERA:
		break;
	case Action::PICK_IN_SCENE:
		m_InspectionPickArmed = command.enabled;
		m_InspectionPickReleased = false;
		// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto camera = m_Camera.lock(); camera && command.enabled)
		{
			camera->Set_MouseLookEnabled(false);
		}
		break;
	case Action::FOCUS:
	{
		float3_t center = item->position;
		float radius = 2.f;
		vector<CWorldSequencePlayer::OBJECT_INSPECTION_SAMPLE> samples;

		m_Active->Collect_ObjectInspectionSamples(samples);

		for (const auto& sample : samples)
		{
			// 판단 3. 이번 순회의 ID 기준은 item이다. sample.instanceId 값이 다르면 이 항목을 건너뛴다.
			if (sample.instanceId != item->instanceId || sample.slotId != item->slotId || !sample.object)
			{
				continue;
			}

			const auto& model = sample.object->Get_Model();
			float3_t minimum{}, maximum{};

			// 판단 4. XMLoadFloat3도 maximum를 사용하므로 먼저 Try_GetCurrentPoseBounds의 결과를 확인한다. 여기서 반복 또는 분기 처리를 마친다.
			if (!model || !model->Try_GetCurrentPoseBounds(minimum, maximum))
			{
				break;
			}

			const auto world = XMLoadFloat4x4(&sample.object->Get_SampledWorld());
			const auto localCenter = (XMLoadFloat3(&minimum) + XMLoadFloat3(&maximum)) * .5f;
			const auto worldCenter = XMVector3TransformCoord(localCenter, world);

			XMStoreFloat3(&center, worldCenter);
			radius = .1f;

			for (unsigned mask = 0; mask < 8; ++mask)
			{
				const auto corner = XMVectorSet(
					mask & 1 ? maximum.x : minimum.x,
					mask & 2 ? maximum.y : minimum.y,
					mask & 4 ? maximum.z : minimum.z,
					1.f);

				radius =
					(std::max)(radius,
							   XMVectorGetX(XMVector3Length(XMVector3TransformCoord(corner, world) - worldCenter)));
			}

			break;
		}

		if (const auto camera = m_Camera.lock())
		{
			camera->Frame_Area(center, radius * 2.5f);
		}

		break;
	}
	default:
		status = "Unsupported Movie inspection command.";
		return false;
	}

	if (command.action == Action::SELECT || command.action == Action::SOLO || command.action == Action::FOCUS)
	{
		m_InspectionSelectedInstance = item->instanceId;
		m_InspectionSelectedSlot = item->slotId;
		++m_InspectionSelectionGeneration;
	}

	Apply_WorldInspection();
	status =
		command.action == Action::PICK_IN_SCENE && command.enabled
			? "Click a WORLD model in the scene. Picking uses posed triangles; texture alpha is not sampled. TAB restores mouse look."
			: "Movie inspection updated. Solo/Mute and camera inspection are temporary; playback time is unchanged.";
	m_InspectionStatus = status;

	return true;
}

// m_Active->Collect_ObjectInspectionSamples에 samples를 인자로 전달한다.
bool CClassSelectionPresentation::Pick_WorldInspection(
	const float3_t& origin, const float3_t& direction, string& status)
{
	// 판단 1. m_Active의 멤버 Collect_ObjectInspectionSamples에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Active || !m_Scene)
	{
		status = "Play a Movie before picking its WORLD models.";
		return false;
	}

	vector<CWorldSequencePlayer::OBJECT_INSPECTION_SAMPLE> samples;

	m_Active->Collect_ObjectInspectionSamples(samples);

	const CWorldSequencePlayer::OBJECT_INSPECTION_SAMPLE* closest = nullptr;
	float distance = (numeric_limits<float>::max)();
	uint32_t mesh = UINT32_MAX;

	for (const auto& sample : samples)
	{
		float candidate = 0.f;
		uint32_t candidateMesh = UINT32_MAX;

		if (sample.object && sample.object->Try_PickInspection(origin, direction, candidate, candidateMesh) &&
			candidate < distance)
		{
			closest = &sample;
			distance = candidate;
			mesh = candidateMesh;
		}
	}

	// 판단 2. closest의 멤버 instanceId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!closest)
	{
		status = "No drawn Movie WORLD triangle was hit. Background and Effect elements are separate rows.";
		return false;
	}

	CLASS_MOVIE_INSPECTION_COMMAND select{
		CLASS_MOVIE_INSPECTION_ACTION::SELECT,
		CLASS_MOVIE_TIMELINE::Make_ModelBoxId(closest->instanceId, closest->slotId)};

	if (!Inspect_World(m_Scene->classId, m_Looping, select, status))
	{
		return false;
	}

	m_InspectionPickedMesh = mesh;
	status = "Picked " + closest->objectId + " / mesh " + std::to_string(mesh);

	if (const auto& model = closest->object->Get_Model(); model && mesh < model->Get_NumMeshes())
	{
		status += " / " + model->Get_MaterialName(mesh);
	}

	m_InspectionStatus = status;

	return true;
}

// 직접 호출 · CLevel_CharacterSelect::Update_ShowcasePresentation(Level_CharacterSelect.cpp)
// false 값을 m_InspectionPickReleased에 기록한다. game.SetMouseButtonBlocked에 Engine::DIM::LB, true를 인자로 전달한다.
void CClassSelectionPresentation::Update_InspectionPicking(const bool productPointerHovered)
{
#ifdef _DEBUG
	if (!m_InspectionPickArmed || !m_Active)
	{
		return;
	}
	auto& game = CGameInstance::Get();
	const bool down = (game.Get_DIMouseStateRaw(Engine::DIM::LB) & 0x80) != 0;
	if (!down)
	{
		m_InspectionPickReleased = true;
		return;
	}
	if (!m_InspectionPickReleased)
	{
		return;
	}
	m_InspectionPickReleased = false;
	// 판단 1. 도구의 월드 선택은 현재 창에 포커스가 있고 제품 UI가 소비하지 않은 클릭만 사용한다. 같은 클릭으로 화면 위젯과 장면 객체가 함께 선택되지 않게 한다.
	if (GetForegroundWindow() != g_hWnd || productPointerHovered || CUIInputRouter::Get().Is_MouseClaimedThisFrame() ||
		(ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse))
	{
		return;
	}
	::POINT cursor{};
	const auto viewport = game.Get_ViewportSize();
	if (!GetCursorPos(&cursor) || !ScreenToClient(g_hWnd, &cursor) || viewport.x <= 0.f || viewport.y <= 0.f ||
		cursor.x < 0 || cursor.y < 0 || cursor.x >= viewport.x || cursor.y >= viewport.y)
	{
		return;
	}
	const auto projection = XMLoadFloat4x4(game.Get_Transform(Engine::D3DTS::PROJ));
	const auto view = XMLoadFloat4x4(game.Get_Transform(Engine::D3DTS::VIEW));
	const auto nearPoint = XMVector3Unproject(
		XMVectorSet(float(cursor.x), float(cursor.y), 0.f, 1.f),
		0.f,
		0.f,
		viewport.x,
		viewport.y,
		0.f,
		1.f,
		projection,
		view,
		XMMatrixIdentity());
	const auto farPoint = XMVector3Unproject(
		XMVectorSet(float(cursor.x), float(cursor.y), 1.f, 1.f),
		0.f,
		0.f,
		viewport.x,
		viewport.y,
		0.f,
		1.f,
		projection,
		view,
		XMMatrixIdentity());
	float3_t origin{}, direction{};
	XMStoreFloat3(&origin, nearPoint);
	XMStoreFloat3(&direction, XMVector3Normalize(farPoint - nearPoint));
	m_InspectionPickArmed = false;
	(void)Pick_WorldInspection(origin, direction, m_InspectionStatus);
	game.SetMouseButtonBlocked(Engine::DIM::LB, true);
#endif
}

// 현재 검사 직업과 활성 장면의 직업·배경 선택 상태를 비교해 검사 배경을 표시할지 정한다.
bool CClassSelectionPresentation::Is_InspectionBackgroundVisible() const
{
	return !m_Scene || m_Scene->classId != m_InspectionClass || m_InspectionShowBackground;
}

// document.Find_Instance에 id를 인자로 전달한다.
bool CClassSelectionPresentation::Validate_WorldExclusions(
	const vector<SCENE>& scenes, const CWorldSequenceDocument& document, string& status)
{
	for (const auto& scene : scenes)
	{
		set<string> objects;

		// 판단 1. 인트로와 반복은 서로 다른 인스턴스를 참조할 수 있다. 두 단계의 바인딩을 모두 확인해야 장면과 겹치는 월드 배치를 찾을 수 있다.
		for (const auto* phase : {&scene.intro, &scene.loop})
		{
			for (const auto& id : phase->instanceIds)
			{
				if (const auto* instance = document.Find_Instance(id))
				{
					for (const auto& binding : instance->bindings)
					{
						if (document.Find_ObjectResource(binding.targetId))
						{
							objects.insert(binding.targetId);
						}
					}
				}
			}
		}

		for (const auto& id : scene.excludedWorldObjectIds)
		{
			if (!objects.contains(id))
			{
				status = "WORLD exclusion does not belong to this Movie: " + scene.classId + " / " + id;
				return false;
			}
		}
	}

	return true;
}

// m_Active->Collect_ObjectInspectionSamples에 samples를 인자로 전달한다.
void CClassSelectionPresentation::Apply_WorldInspection()
{
	if (!m_Active || !m_Scene)
	{
		return;
	}

	const bool current = m_Scene->classId == m_InspectionClass;
	vector<CWorldSequencePlayer::OBJECT_INSPECTION_SAMPLE> samples;

	m_Active->Collect_ObjectInspectionSamples(samples);

	for (const auto& sample : samples)
	{
		// 판단 1. sample.object의 멤버 Set_InspectionState에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!sample.object)
		{
			continue;
		}

		const bool enabled =
			!Excluded(*m_Scene, sample.objectId) &&
			(!current || (!m_InspectionMutedObjects.contains(sample.objectId) &&
						  (m_InspectionSoloObject.empty() || m_InspectionSoloObject == sample.objectId)));

		sample.object->Set_InspectionState(
			enabled,
			current && sample.instanceId == m_InspectionSelectedInstance && sample.slotId == m_InspectionSelectedSlot);
	}

	for (const auto& [id, effect] : m_Effects)
	{
		CEffectPresentationService::Set_WorldRootInspectionVisible(effect.handle, !current || m_InspectionShowEffects);
	}
}
NS_END
