// Composition의 카메라 occurrence와 Area 소유 shot 편집을 연결한다. 공유 shot의 소비자를 보여 주며 저장은 기존 Level 카메라 저작 경로에 맡긴다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "KoukuSaydonActionWorkbench_CameraLookup.h"

// 이 도메인에서 직접 사용하는 런타임/저작 자료의 선언이다.
#include "Level_KoukuSaydonArena.h"
#include "CameraTool.h"
#include "AnimationTargetService.h"
#include "GameInstance.h"
// 열린 Camera 창과 소비자 목록 재구성 시간을 F7에서 각각 관찰한다.
#include "Profiler.h"
#include "ValtanCinematicCameraController.h"

// 후보 값 복사, stable ID 조회, 시간/좌표 계산에 필요한 표준 타입이다.

// 선택 shot을 참조하는 resource ID만 호출 동안 차용해 occurrence별 전체 resource 검색을 피한다.

#include "KoukuWorkbenchPresentationOperations.h"

using namespace Client::KoukuWorkbenchCamera;

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client::KoukuWorkbenchCamera)
// 같은 stable shot을 재생하는 Composition 박스와 Area AUTO trigger를 수집한다.
// 재구성 때만 호출하며 resource ID view는 document가 살아 있는 이 호출 안에서만 차용한다.
// 같은 ID의 잘못된 중복 정의도 기존 결과 개수·순서를 유지해 공유 편집 잠금 판정을 바꾸지 않는다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Get_CameraConsumers
vector<string> Camera_Consumers(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string_view shotId,
	const bool patternOnly,
	const string_view sequenceInstanceId)
{
	unordered_map<string_view, size_t> cameraResourceCounts;

	for (const auto& resource : document.PresentationResources)
	{
		if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA && resource.strAssetId == shotId)
		{
			++cameraResourceCounts[resource.strResourceId];
		}
	}

	vector<string> consumers;
	const auto collect = [&](const string& owner, const vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>& rows)
	{
		// 판단 1. consumers에 넣을 값은 rows의 각 항목에서 가져온다.
		for (const auto& row : rows)
		{
			const auto found = cameraResourceCounts.find(row.strResourceId);

			// 판단 1-1. cameraResourceCounts의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (found == cameraResourceCounts.end())
			{
				continue;
			}

			for (size_t i = 0u; i < found->second; ++i)
			{
				consumers.push_back(owner + " / " + row.strOccurrenceId + " @ " + std::to_string(row.iStartMs) + " ms");
			}
		}
	};

	for (const auto& pattern : document.Patterns)
	{
		collect(pattern.strDisplayName, pattern.PresentationOccurrences);
	}

	for (const auto& bundle : document.Bundles)
	{
		collect(bundle.strDisplayName, bundle.PresentationOccurrences);
	}

	if (!patternOnly)
	{
		consumers.push_back(
			sequenceInstanceId.empty() ? string("Area AUTO camera box")
									   : "Area AUTO with " + string(sequenceInstanceId));
	}

	return consumers;
}
NS_END

NS_BEGIN(Client)

// ALT V 원본 Preview는 기존 recovery sampler를 차용한다. Append는 현재 보스 frame을
// 새 Area Camera shot에 고정해 원본과 독립된 native Camera occurrence를 현재 Pattern에 추가한다.
void CKoukuSaydonActionWorkbench::Render_RecoveryCameraActions(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& source)
{
	ImGui::TextWrapped("%s", source.strDisplayName.c_str());

	const auto resolveRoot = [&](float4x4_t& root, float& aspect)
	{
		const auto* projection = CGameInstance::Get().Get_Transform(D3DTS::PROJ);

		// 판단 1. projection->_11가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!projection || !std::isfinite(projection->_11) || projection->_11 <= 0.f ||
			!std::isfinite(projection->_22) || projection->_22 <= 0.f)
		{
			m_strStatus = "The current camera projection is unavailable.";
			return false;
		}

		aspect = projection->_22 / projection->_11;

		const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
		ANIMATION_MODEL_TARGET_VIEW model;

		if (pattern && m_Workbench.m_pAuthoring &&
			m_Workbench.m_pAuthoring->Resolve_PatternModel(*pattern, ANIMATION_BONE_TARGET::BODY, model))
		{
			root = model.TargetRoot;
			return true;
		}

		// Resources의 Load Model도 같은 typed target에 연결된다. 다른 모델이 선택되어
		// 있으면 그 위치를 이 Pattern의 root로 간주하지 않고 로드를 요청한다.
		if (pattern &&
			CAnimationTargetService::Resolve_AssetName() ==
				CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(pattern->strActorProfileId) &&
			CAnimationTargetService::Resolve_RootTransform(&root))
		{
			return true;
		}

		m_strStatus = "Load the selected Pattern model before previewing or importing its Camera.";
		return false;
	};

	if (ImGui::Button("Preview Camera"))
	{
		float4x4_t root;
		float aspect = 0.f;

		if (resolveRoot(root, aspect))
		{
			if (m_Workbench.m_pAuthoring)
			{
				(void)m_Workbench.m_pAuthoring
					->Play_RecoveryCameraPreview(source.strAssetId, source.strElementId, root, m_strStatus);
			}
			else
			{
				m_strStatus = "Camera preview owner is unavailable in this workspace.";
			}
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Append Camera at Cursor"))
	{
		auto* level = CLevel_KoukuSaydonArena::Get_Active();
		const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
		float4x4_t root;
		float aspect = 0.f;
		EFFECT_CAMERA_ROW camera;

		if (!level || !pattern || !pattern->strLoadError.empty())
		{
			m_strStatus = "Select a valid KoukuSaydon Pattern before appending a Camera.";
		}
		else if (CEffectRecoveryCamera::Load_Resource(source.strAssetId, source.strElementId, camera, m_strStatus))
		{
			const auto duration = Pattern_DurationMs(*pattern);

			if (m_TimelinePanel.cursorMs >= duration || camera.cue.iDurationMs > duration - m_TimelinePanel.cursorMs)
			{
				m_strStatus =
					"The full Camera cut does not fit after this cursor. Extend the Pattern or move the cursor; no keys were trimmed.";
			}
			else if (resolveRoot(root, aspect))
			{
				string shotId;

				if (level->Import_RecoveryCameraShot(
						source.strAssetId,
						source.strElementId,
						root,
						aspect,
						shotId,
						m_strStatus))
				{
					auto native = source;
					native.strResourceKind.clear();
					native.strElementId.clear();
					native.strAssetId = shotId;
					native.strDisplayName = camera.label;
					native.iDurationMs = camera.cue.iDurationMs;

					if (!Append_PresentationSource(native, m_strStatus))
					{
						string rollback;
						(void)level->Discard_UnsavedCameraShot(shotId, rollback);
					}
					else
					{
						m_CameraPanel.windowShotId = shotId;
						m_CameraPanel.keyId.clear();
						m_CameraPanel.windowOpen = true;
						m_CameraPanel.windowPatternId = m_strSelectedPatternId;
						m_CameraPanel.windowOccurrenceId = m_SelectedBoxes[BOX_DETAIL_TRACK::PRESENTATION];
						m_bPresentationResourceRefreshRequested = true;
						m_strStatus =
							"Appended a native Camera copy with every source key. Save Camera, then Save Composition; the original ALT V camera is unchanged.";
					}
				}
			}
		}
	}

	ImGui::TextWrapped(
		"Camera copy uses the loaded Boss frame and current viewport aspect. Its keys are saved by the Area Camera owner.");

	// 판단 2. ‘Camera status’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (!m_strStatus.empty() && ImGui::TreeNode("Camera status"))
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
		ImGui::TreePop();
	}
}

// 독립 Composition Camera 창의 공유 소비자 목록을 값으로 보관한다.
// UI thread의 draft generation은 편집·Reload·Undo마다 증가한다. Area shot의 AUTO 설정과
// stable ID도 비교하므로 저장/재로드로 Level의 vector가 교체되어도 이전 포인터를 사용하지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_CameraWindow
const vector<string>& CKoukuSaydonActionWorkbench::Get_CameraConsumers(
	const string_view shotId, const bool patternOnly, const string_view sequenceInstanceId)
{
	auto& view = m_CameraPanel.consumerView;

	if (!view.valid || view.draftGeneration != Get_DraftGeneration() || view.shotId != shotId ||
		view.patternOnly != patternOnly || view.sequenceInstanceId != sequenceInstanceId)
	{
		// Engine::CProfilerScope rebuildScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.CameraConsumers.Rebuild");
		view.rows = Camera_Consumers(m_DraftEditor.Read(), shotId, patternOnly, sequenceInstanceId);
		view.draftGeneration = Get_DraftGeneration();
		view.shotId = shotId;
		view.patternOnly = patternOnly;
		view.sequenceInstanceId = sequenceInstanceId;
		view.valid = true;
	}

	return view.rows;
}

// Resources와 Box Detail은 전용 Composition Camera 창의 진입 버튼만 제공한다.
// 중복 Area 편집기는 없애고, 실제 shot 검증·공유 편집 잠금·저장은 그 창의 기존 Level API에 남긴다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BundleCommonDetails
void CKoukuSaydonActionWorkbench::Render_CameraAuthoring(
	const string_view shotId, const string_view patternId, const string_view occurrenceId)
{
	// 판단 1. ‘Open Composition Camera’에 선택 입력이 들어온 프레임에만 m_CameraPanel.windowShotId에 string(shotId) 값을
	// 저장한다.
	if (ImGui::Button("Open Composition Camera"))
	{
		m_CameraPanel.windowShotId = string(shotId);
		m_CameraPanel.keyId.clear();
		m_CameraPanel.windowOpen = true;
		// Sequence 박스에서 열면 그 시계를 함께 사용하고, Resource 행에서 열면 shot만 편집한다.
		m_CameraPanel.windowPatternId = string(patternId);
		m_CameraPanel.windowOccurrenceId = string(occurrenceId);
	}
}

// 별도 Camera 창의 shot/key 편집 흐름이다. Area 소유 shot과 Composition occurrence 연결을 구분하며 공유 shot 수정과 저장은 기존 Level API에 맡긴다.
// Render/End_WorkbenchFrame이 호출하는 독립 창이다. shot과 key 선택 ID는 세션에 남기고
// Level 소유 shot은 매 프레임 복사해 편집한다. Update가 거절되면 기존 shot을 다시 조회해 preview한다.
// 전용 shot 생성으로 Composition이 교체되는 분기는 ImGui ID/창 scope를 닫고 즉시 끝낸다.
void CKoukuSaydonActionWorkbench::Render_CameraWindow()
{
	if (!m_CameraPanel.windowOpen)
	{
		return;
	}

	// Engine::CProfilerScope windowScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.CameraWindow");
	ImGui::SetNextWindowSize({660.f, 740.f}, ImGuiCond_FirstUseEver);

	const char* title = m_bSequenceWorkspace ? "Composition Camera###SequenceCompositionCamera"
											 : "Composition Camera###ActionCompositionCamera";

	if (!ImGui::Begin(title, &m_CameraPanel.windowOpen))
	{
		ImGui::End();
		return;
	}

	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. level의 멤버 Reload_CameraShotAuthoring에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!level)
	{
		ImGui::TextWrapped("Enter KoukuSaydon to author its camera actions.");
		ImGui::End();
		return;
	}

	if (ImGui::Button("Reload Cameras"))
	{
		if (level->Reload_CameraShotAuthoring(m_strStatus))
		{
			m_bPresentationResourceRefreshRequested = true;
		}
	}

	if (!level->Ensure_CameraShotAuthoring(m_strStatus))
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
		ImGui::TextWrapped("Repair the Camera source, then use Reload Cameras to retry.");
		ImGui::End();
		return;
	}

	ImGui::SameLine();

	if (ImGui::Button("Create Camera Action"))
	{
		ImGui::OpenPopup("Create Camera Action##Camera");
	}

	if (ImGui::BeginPopupModal("Create Camera Action##Camera", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::InputText("Name", m_CameraPanel.newActionName, std::size(m_CameraPanel.newActionName));
		ImGui::TextWrapped(
			"The current view becomes the first position. Capture later positions at their arrival times.");
		ImGui::BeginDisabled(!m_CameraPanel.newActionName[0]);

		if (ImGui::Button("Create"))
		{
			string id;

			if (level->Create_CameraShot(m_CameraPanel.newActionName, id, m_strStatus))
			{
				m_CameraPanel.windowShotId = id;
				m_CameraPanel.keyId.clear();
				m_CameraPanel.captureMs = 1000;
				m_CameraPanel.windowPatternId.clear();
				m_CameraPanel.windowOccurrenceId.clear();
				m_strSelectedPresentationSourceId =
					std::to_string(static_cast<int>(KOUKU_SAYDON_PRESENTATION_KIND::CAMERA)) + "::" + id;
				m_CameraPanel.newActionName[0] = '\0';
				m_bPresentationResourceRefreshRequested = true;
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::TextWrapped("%s", m_strStatus.c_str());
		ImGui::EndPopup();
	}

	ImGui::SameLine();

	if (ImGui::Button("Save Camera"))
	{
		if (level->Save_CameraShots(m_strStatus))
		{
			m_bPresentationResourceRefreshRequested = true;
		}
	}

	const auto& shots = level->Get_CameraShots();
	const auto* selected = Find_AuthoringCamera(m_CameraPanel.windowShotId);

	// 판단 2. ‘Camera Action’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Camera Action", selected ? selected->strDisplayName.c_str() : "Choose camera action"))
	{
		for (const auto& item : shots)
		{
			if (ImGui::Selectable(
					(item.strDisplayName + "###" + item.strShotId).c_str(),
					item.strShotId == m_CameraPanel.windowShotId))
			{
				m_CameraPanel.windowShotId = item.strShotId;
				m_CameraPanel.keyId.clear();
				m_CameraPanel.windowPatternId.clear();
				m_CameraPanel.windowOccurrenceId.clear();
			}
		}

		ImGui::EndCombo();
	}

	selected = Find_AuthoringCamera(m_CameraPanel.windowShotId);

	if (!selected)
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
		ImGui::End();
		return;
	}

	auto shot = *selected;
	auto cue = CLevel_KoukuSaydonArena::CameraShot_ToCue(shot);
	ImGui::PushID(shot.strShotId.c_str());
	ImGui::TextDisabled("%s | %zu positions | %u ms", shot.strShotId.c_str(), cue.Keyframes.size(), cue.iDurationMs);

	// 아래 편집은 같은 stable shot을 변경하므로 먼저 영향을 받는 소비자를 보여 준다.
	const auto& consumers = Get_CameraConsumers(shot.strShotId, shot.bPatternOnly, shot.strSequenceInstanceId);
	const bool sharedShot = consumers.size() > 1u;
	const bool locked = sharedShot && m_CameraPanel.sharedEditShotId != shot.strShotId;
	const auto* contextPattern = Find_Pattern(m_DraftEditor.Read(), m_CameraPanel.windowPatternId);
	const auto* contextBox =
		contextPattern ? Find_PresentationBox(*contextPattern, m_CameraPanel.windowOccurrenceId) : nullptr;
	const auto* contextResource =
		contextBox ? Find_PresentationResource(m_DraftEditor.Read(), contextBox->strResourceId) : nullptr;
	const bool boxContext = contextResource && contextResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA &&
							contextResource->strAssetId == shot.strShotId;

	ImGui::Text("Played by %zu", consumers.size());

	for (const auto& consumer : consumers)
	{
		ImGui::BulletText("%s", consumer.c_str());
	}

	if (sharedShot)
	{
		bool allowShared = !locked;

		if (ImGui::Checkbox("Edit this shared shot for every consumer above", &allowShared))
		{
			m_CameraPanel.sharedEditShotId = allowShared ? shot.strShotId : string();
		}

		if (boxContext && ImGui::Button("Make dedicated shot for this box") &&
			Make_DedicatedCameraShot(contextPattern->strPatternId, contextBox->strOccurrenceId, m_strStatus))
		{
			ImGui::TextWrapped("%s", m_strStatus.c_str());
			ImGui::PopID();
			ImGui::End();
			return;
		}
	}

	if (boxContext)
	{
		ImGui::TextWrapped(
			"Sequence box %s / %s starts at %u ms for %u ms. Shot time T plays at Sequence time %u + T ms.",
			contextPattern->strDisplayName.c_str(),
			contextBox->strOccurrenceId.c_str(),
			contextBox->iStartMs,
			contextBox->iDurationMs,
			contextBox->iStartMs);
	}
	else
	{
		ImGui::TextDisabled("Open from a Sequence CAMERA box to map shot time to Sequence time.");
	}

	if (boxContext && m_PreviewPanel.playback.bPlaying &&
		m_PreviewPanel.playback.strPatternId == contextPattern->strPatternId)
	{
		ImGui::Text(
			"Sequence preview %u ms%s = shot %lld ms",
			m_PreviewPanel.playback.iClockMs,
			m_PreviewPanel.playback.bPaused ? " (paused)" : "",
			static_cast<long long>(m_PreviewPanel.playback.iClockMs) - static_cast<long long>(contextBox->iStartMs));
	}

	if (shot.followsPlayer)
	{
		ImGui::TextWrapped(
			"This action follows PLAYER. Capture a world path explicitly to replace that follow framing.");
		ImGui::BeginDisabled(locked);

		if (ImGui::Button("Convert to world camera path"))
		{
			VALTAN_CINEMATIC_CAMERA_POSE pose;

			if (CCameraTool::Capture_ViewPose(pose))
			{
				shot.followsPlayer = false;
				shot.hasCameraTrack = true;
				cue.Keyframes = {
					{shot.strShotId + ".p1", 0u, pose.vEye, pose.vLookAt, pose.fFovYDegrees, pose.vUp, true}};
				shot.CameraTrack = cue;
				shot.vEye = pose.vEye;
				shot.vLookAt = pose.vLookAt;
				shot.fFovYDegrees = pose.fFovYDegrees;
				(void)level->Update_CameraShot(shot, m_strStatus);
			}
			else
			{
				m_strStatus = "Current camera pose is unavailable; the action was preserved.";
			}
		}

		ImGui::EndDisabled();
		ImGui::TextWrapped("%s", m_strStatus.c_str());
		ImGui::PopID();
		ImGui::End();
		return;
	}

	bool changed = false;
	ImGui::BeginDisabled(locked);
	char name[129]{};
	(void)Copy_Text(name, std::size(name), shot.strDisplayName);

	if (ImGui::InputText("Action name", name, std::size(name)))
	{
		shot.strDisplayName = name;
		changed = true;
	}

	int entry = static_cast<int>(shot.iBlendInMs), exit = static_cast<int>(shot.iBlendOutMs);

	if (ImGui::InputInt("Entry blend ms", &entry))
	{
		shot.iBlendInMs = std::clamp(entry, 0, 10000);
		changed = true;
	}

	if (ImGui::InputInt("Return ms", &exit))
	{
		shot.iBlendOutMs = std::clamp(exit, 0, 10000);
		changed = true;
	}

	int interpolation = static_cast<int>(cue.eInterpolation), easing = static_cast<int>(cue.eEasing);

	if (ImGui::Combo("Position path", &interpolation, "Linear\0Catmull-Rom\0"))
	{
		cue.eInterpolation = static_cast<VALTAN_CINEMATIC_CAMERA_INTERPOLATION>(interpolation);
		changed = true;
	}

	if (ImGui::Combo("Segment easing", &easing, "Linear\0Smoothstep\0Hold\0"))
	{
		cue.eEasing = static_cast<VALTAN_CINEMATIC_CAMERA_EASING>(easing);
		changed = true;
	}

	ImGui::InputInt("Capture arrival ms", &m_CameraPanel.captureMs);
	m_CameraPanel.captureMs = std::clamp(m_CameraPanel.captureMs, 0, 120000);

	if (ImGui::Button("Capture Pos + Rot"))
	{
		VALTAN_CINEMATIC_CAMERA_POSE pose;

		if (!CCameraTool::Capture_ViewPose(pose))
		{
			m_strStatus = "Current camera pose is unavailable; the action was preserved.";
		}
		else
		{
			const auto time = static_cast<uint32_t>(m_CameraPanel.captureMs);
			auto found = std::find_if(
				cue.Keyframes.begin(),
				cue.Keyframes.end(),
				[time](const auto& key)
				{
					return key.iTimeMs == time;
				});

			if (found == cue.Keyframes.end() && cue.Keyframes.size() >= 64u)
			{
				m_strStatus = "Camera position limit is 64.";
			}
			else
			{
				VALTAN_CINEMATIC_CAMERA_KEYFRAME key;
				key.iTimeMs = time;
				key.vEye = pose.vEye;
				key.vLookAt = pose.vLookAt;
				key.fFovYDegrees = pose.fFovYDegrees;
				key.vUp = pose.vUp;
				key.hasUp = true;

				// 판단 3. found가 cue.Keyframes의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (found != cue.Keyframes.end())
				{
					key.strSceneId = found->strSceneId;
					*found = key;
				}
				else
				{
					for (uint32_t ordinal = 1u; ordinal <= 65u; ++ordinal)
					{
						key.strSceneId = shot.strShotId + ".p" + std::to_string(ordinal);

						if (std::none_of(
								cue.Keyframes.begin(),
								cue.Keyframes.end(),
								[&](const auto& row)
								{
									return row.strSceneId == key.strSceneId;
								}))
						{
							break;
						}
					}

					cue.Keyframes.push_back(key);
				}

				m_CameraPanel.keyId = key.strSceneId;
				changed = true;
				m_CameraPanel.captureMs = (std::min)(120000, m_CameraPanel.captureMs + 1000);
			}
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Stop camera preview"))
	{
		m_bPresentationPreviewRequestPending = false;
		level->Stop_CompositionCamera(true);
	}

	if (ImGui::BeginListBox("Positions", {-1.f, 150.f}))
	{
		for (const auto& key : cue.Keyframes)
		{
			const auto label = std::to_string(key.iTimeMs) + " ms / " + key.strSceneId;

			if (ImGui::Selectable(label.c_str(), m_CameraPanel.keyId == key.strSceneId))
			{
				m_CameraPanel.keyId = key.strSceneId;
			}
		}

		ImGui::EndListBox();
	}

	auto key = std::find_if(
		cue.Keyframes.begin(),
		cue.Keyframes.end(),
		[&](const auto& item)
		{
			return item.strSceneId == m_CameraPanel.keyId;
		});

	if (key == cue.Keyframes.end() && !cue.Keyframes.empty())
	{
		key = cue.Keyframes.begin();
		m_CameraPanel.keyId = key->strSceneId;
	}

	if (boxContext && key != cue.Keyframes.end())
	{
		const auto sequenceMs = (std::min)(contextBox->iStartMs + key->iTimeMs, Pattern_DurationMs(*contextPattern));
		ImGui::Text("Selected position %u ms = Sequence %u ms", key->iTimeMs, contextBox->iStartMs + key->iTimeMs);

		// 판단 4. 실행 중 Sequence는 PAUSE로 먼저 seek하고, 없으면 해당 key에서 정지한 Sequence를 연다.
		if (ImGui::Button("Pause Sequence at this position"))
		{
			if (m_PreviewPanel.playback.bPlaying &&
				m_PreviewPanel.playback.strPatternId == contextPattern->strPatternId)
			{
				m_TimelinePanel.cursorPatternId = contextPattern->strPatternId;
				m_TimelinePanel.cursorMs = sequenceMs;
				m_PreviewPanel.pendingSeekMs = sequenceMs;
				m_PreviewPanel.pendingTransport = KOUKU_PREVIEW_TRANSPORT::PAUSE;
				m_strStatus =
					"Sequence paused at " + std::to_string(sequenceMs) + " ms; camera edits re-evaluate at this time.";
			}
			else
			{
				(void)Request_PatternPreview(contextPattern->strPatternId, sequenceMs, m_strStatus, true);
			}
		}
	}

	ImGui::BeginDisabled(locked);

	if (key != cue.Keyframes.end())
	{
		int time = static_cast<int>(key->iTimeMs);

		if (ImGui::InputInt("Arrival time ms", &time))
		{
			key->iTimeMs = std::clamp(time, 0, 120000);
			changed = true;
		}

		const auto direction = XMLoadFloat3(&key->vLookAt) - XMLoadFloat3(&key->vEye);
		const auto forward = XMVector3Normalize(direction);
		float3_t look;

		XMStoreFloat3(&look, forward);

		const float pitch = std::asin(std::clamp(-look.y, -1.f, 1.f)), yaw = std::atan2(look.x, look.z);
		const auto basis = XMMatrixRotationRollPitchYaw(pitch, yaw, 0.f);
		const auto up = XMLoadFloat3(&key->vUp);
		const float roll =
			key->hasUp
				? std::atan2(-XMVectorGetX(XMVector3Dot(up, basis.r[0])), XMVectorGetX(XMVector3Dot(up, basis.r[1])))
				: 0.f;
		float3_t rotation{XMConvertToDegrees(pitch), XMConvertToDegrees(yaw), XMConvertToDegrees(roll)};
		float3_t position = key->vEye;
		const bool positionChanged = ImGui::DragFloat3("Pos", &position.x, .05f);
		const bool rotationChanged = ImGui::DragFloat3("Rot / pitch yaw roll", &rotation.x, .1f);

		if (positionChanged || rotationChanged)
		{
			const auto edited = XMMatrixRotationRollPitchYaw(
				XMConvertToRadians(rotation.x),
				XMConvertToRadians(rotation.y),
				XMConvertToRadians(rotation.z));

			key->vEye = position;
			XMStoreFloat3(
				&key->vLookAt,
				XMLoadFloat3(&position) + edited.r[2] * XMVectorGetX(XMVector3Length(direction)));
			XMStoreFloat3(&key->vUp, edited.r[1]);
			key->hasUp = true;
			changed = true;
		}

		changed |= ImGui::DragFloat("FOV Y", &key->fFovYDegrees, .1f, 1.01f, 178.99f);

		if (key != cue.Keyframes.begin())
		{
			const auto& previous = *std::prev(key);
			const float distance =
				XMVectorGetX(XMVector3Length(XMLoadFloat3(&key->vEye) - XMLoadFloat3(&previous.vEye)));
			const auto span = static_cast<int64_t>(key->iTimeMs) - previous.iTimeMs;
			ImGui::Text(
				"Segment: %.3f units / %.3f s = %.3f units/s (straight-line average)",
				distance,
				span * .001,
				span > 0 ? distance * 1000.0 / span : 0.0);
		}

		ImGui::BeginDisabled(cue.Keyframes.size() <= 1u);

		if (ImGui::Button("Delete position"))
		{
			cue.Keyframes.erase(key);
			m_CameraPanel.keyId.clear();
			changed = true;

			const auto firstTime = cue.Keyframes.front().iTimeMs;

			for (auto& row : cue.Keyframes)
			{
				row.iTimeMs -= firstTime;
			}
		}

		ImGui::EndDisabled();
	}

	if (cue.Keyframes.size() == 1u)
	{
		int duration = static_cast<int>(cue.iDurationMs);

		if (ImGui::InputInt("Static duration ms", &duration))
		{
			cue.iDurationMs = std::clamp(duration, 1, 120000);
			changed = true;
		}
	}

	ImGui::EndDisabled();

	if (changed)
	{
		std::stable_sort(
			cue.Keyframes.begin(),
			cue.Keyframes.end(),
			[](const auto& left, const auto& right)
			{
				return left.iTimeMs < right.iTimeMs;
			});

		if (cue.Keyframes.size() > 1u)
		{
			cue.iDurationMs = cue.Keyframes.back().iTimeMs;
		}

		shot.hasCameraTrack = true;
		shot.CameraTrack = cue;
		shot.iDefaultHoldMs = cue.iDurationMs > shot.iBlendInMs ? cue.iDurationMs - shot.iBlendInMs : 0u;
		shot.vEye = cue.Keyframes.front().vEye;
		shot.vLookAt = cue.Keyframes.front().vLookAt;
		shot.fFovYDegrees = cue.Keyframes.front().fFovYDegrees;

		if (shot.iBlendInMs > cue.iDurationMs)
		{
			m_strStatus = "Entry blend exceeds the camera action duration; the previous action was preserved.";
		}
		else
		{
			(void)level->Update_CameraShot(shot, m_strStatus);
		}
	}

	// 검증 뒤 다시 조회하여 거절된 입력이 preview나 resource에 사용되지 않게 한다.
	if (const auto* committed = Find_AuthoringCamera(m_CameraPanel.windowShotId))
	{
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
		resource.eKind = KOUKU_SAYDON_PRESENTATION_KIND::CAMERA;
		resource.strResourceKind.clear();
		resource.strAssetId = committed->strShotId;
		resource.strDisplayName = committed->strDisplayName;
		resource.iDurationMs = Camera_DefaultDuration(resource);

		if (ImGui::Button("Play Camera"))
		{
			Queue_PresentationPreview(resource);
		}

		// 판단 5. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Camera only: World boxes of the Sequence do not play. Use Pause Sequence at this position for the full scene.");
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!Has_Composition());

		if (ImGui::Button("Append Camera at Cursor"))
		{
			string status;
			(void)Append_PresentationSource(resource, status);
		}

		ImGui::EndDisabled();
	}

	ImGui::TextWrapped(
		"F6 Free camera: place the view, then capture. Times set travel speed; rotation includes roll. Save Camera writes the Area source. Append and Composition Save keep the stable shot reference for Sequencer Play.");
	ImGui::TextWrapped(
		"Save Camera writes Data/Maps/Authoring/<Area>/<Area>.camerashots.json. Sequence Save writes the CAMERA box start, length and shot reference in the Composition.");
	ImGui::TextWrapped("%s", m_strStatus.c_str());
	ImGui::PopID();
	ImGui::End();
}

// Camera 창에서 공유 shot을 현재 박스 전용으로 분리할 때 호출한다. Area에는 shot 사본을 만들고,
// Composition 후보에는 새 resource와 해당 occurrence의 참조만 추가한다. 후보 commit이 실패하면
// Discard_UnsavedCameraShot으로 방금 만든 shot의 폐기를 요청하며 기존 Composition 연결은 유지한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_CameraWindow
bool_t CKoukuSaydonActionWorkbench::Make_DedicatedCameraShot(
	const string_view patternIdView, const string_view occurrenceIdView, string& outStatus)
{
	// 입력 view가 m_DraftEditor.Read() 내부를 가리킬 수 있으므로 Commit_Candidate 교체 전에 복사한다.
	const string patternId(patternIdView), occurrenceId(occurrenceIdView);
	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. level의 멤버 Duplicate_CameraShot에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!level || !Has_Composition())
	{
		outStatus = m_strStatus = "Enter KoukuSaydon with a loaded Composition to split a Camera shot.";
		return false;
	}

	auto candidate = m_DraftEditor.Read();
	auto* pattern = Find_Pattern(candidate, patternId);

	if (!pattern || !pattern->strLoadError.empty())
	{
		outStatus = m_strStatus = "The CAMERA box Pattern is unavailable; the Composition was preserved.";
		return false;
	}

	const auto box = std::find_if(
		pattern->PresentationOccurrences.begin(),
		pattern->PresentationOccurrences.end(),
		[&](const auto& row)
		{
			return row.strOccurrenceId == occurrenceId;
		});
	const auto* resource = box == pattern->PresentationOccurrences.end()
							   ? nullptr
							   : Find_PresentationResource(candidate, box->strResourceId);

	if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::CAMERA)
	{
		outStatus = m_strStatus = "Select an existing CAMERA box before splitting its shot.";
		return false;
	}

	if (candidate.iNextPresentationResourceOrdinal >= 1000000u)
	{
		outStatus = m_strStatus = "Presentation resource IDs are exhausted.";
		return false;
	}

	auto dedicated = *resource;
	dedicated.strDisplayName = resource->strDisplayName + " / " + occurrenceId;
	string shotId;

	if (!level->Duplicate_CameraShot(resource->strAssetId, dedicated.strDisplayName, shotId, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	if (dedicated.strDisplayName.size() > 255u)
	{
		dedicated.strDisplayName = shotId;
	}

	dedicated.strResourceId =
		"koukusaydon.g1.presentation." + std::to_string(candidate.iNextPresentationResourceOrdinal++);
	dedicated.strAssetId = shotId;
	// 이 occurrence만 새 리소스로 옮기고 다른 박스는 기존 공유 리소스를 유지한다.
	box->strResourceId = dedicated.strResourceId;

	const auto resourceId = dedicated.strResourceId;
	candidate.PresentationResources.push_back(std::move(dedicated));
	Mark_Draft(candidate, *pattern);

	if (!Commit_Candidate(
			std::move(candidate),
			"CAMERA box now uses a dedicated shot. Save Camera, then Sequence Save.",
			outStatus))
	{
		string ignored;
		(void)level->Discard_UnsavedCameraShot(shotId, ignored);
		return false;
	}

	if (m_BoxDetailKouku.m_PresentationEdit.strOccurrenceId == occurrenceId)
	{
		m_BoxDetailKouku.m_PresentationEdit.strResourceId = resourceId;
	}

	m_CameraPanel.windowShotId = shotId;
	m_CameraPanel.keyId.clear();
	m_CameraPanel.sharedEditShotId.clear();
	m_bPresentationResourceRefreshRequested = true;

	return true;
}

NS_END
