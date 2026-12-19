// 카메라 키의 추가·삭제·시간·자세·구간 이동을 검증하고 시퀀서용 카메라 편집 UI에 적용한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "SequenceCameraEditor.h"

NS_BEGIN(Client)

// 대표 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_CameraWindow
// 화면의 “Add key at cursor” 항목의 입력 분기에서 Add_Key를 호출해 편집 명령을 적용한다.
SEQUENCE_CAMERA_EDITOR_RESULT CSequenceCameraEditor::Render(
	EFFECT_CAMERA_ROW& destination,
	SEQUENCE_CAMERA_EDITOR_STATE& state,
	const uint32_t cursor,
	ISequenceCameraSource* source)
{
	auto row = destination;
	SEQUENCE_CAMERA_EDITOR_RESULT result;

	// 판단 1. row.cue.Keyframes에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (row.cue.Keyframes.empty() || row.upVectors.size() != row.cue.Keyframes.size())
	{
		return result;
	}

	ImGui::PushID(row.id.c_str());
	ImGui::TextDisabled(
		"%s | %s FOV | time stored in ms",
		row.modelRelative ? "Model root" : "World",
		row.horizontalFov ? "Horizontal" : "Vertical");
	ImGui::SetNextItemWidth(110.f);
	ImGui::DragFloat("Display FPS", &state.framesPerSecond, 1.f, 1.f, 240.f, "%.3f");
	state.framesPerSecond =
		std::isfinite(state.framesPerSecond) ? (std::clamp)(state.framesPerSecond, 1.f, 240.f) : 30.f;
	int curve = static_cast<int>(row.cue.eInterpolation), easing = static_cast<int>(row.cue.eEasing);

	// 판단 2. ‘Interpolation’의 값이 실제로 바뀐 경우에만 result.changed에 true 값을 저장한다.
	if (ImGui::Combo("Interpolation", &curve, "Linear\0Catmull-Rom\0"))
	{
		row.cue.eInterpolation = static_cast<VALTAN_CINEMATIC_CAMERA_INTERPOLATION>(curve);
		result.changed = true;
	}

	if (ImGui::Combo("Easing", &easing, "Linear\0Smoothstep\0Hold\0"))
	{
		row.cue.eEasing = static_cast<VALTAN_CINEMATIC_CAMERA_EASING>(easing);
		result.changed = true;
	}

	auto selected =
		std::ranges::find(row.cue.Keyframes, state.selectedKeyId, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::strSceneId);

	// 판단 3. row.cue.Keyframes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 state.selectedKeyId에
	// row.cue.Keyframes.front().strSceneId 값을 저장한다.
	if (selected == row.cue.Keyframes.end())
	{
		state.selectedKeyId = row.cue.Keyframes.front().strSceneId;
		selected = row.cue.Keyframes.begin();
	}

	int index = static_cast<int>(selected - row.cue.Keyframes.begin());

	if (ImGui::Button("Previous key") && index > 0)
	{
		--index;
		state.selectedKeyId = row.cue.Keyframes[index].strSceneId;
		result.seekLocalMs = row.cue.Keyframes[index].iTimeMs;
	}

	ImGui::SameLine();

	if (ImGui::Button("Next key") && index + 1 < static_cast<int>(row.cue.Keyframes.size()))
	{
		++index;
		state.selectedKeyId = row.cue.Keyframes[index].strSceneId;
		result.seekLocalMs = row.cue.Keyframes[index].iTimeMs;
	}

	ImGui::TextDisabled(
		"%zu keys | Delete key keeps the first key and interpolation settings.",
		row.cue.Keyframes.size());

	if (ImGui::BeginListBox("Keys", {-1.f, 500.f}))
	{
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(row.cue.Keyframes.size()));

		while (clipper.Step())
		{
			for (int item = clipper.DisplayStart; item < clipper.DisplayEnd; ++item)
			{
				const auto& key = row.cue.Keyframes[static_cast<size_t>(item)];
				const string label = std::to_string(key.iTimeMs) + " ms | " + key.strSceneId;

				if (ImGui::Selectable(label.c_str(), key.strSceneId == state.selectedKeyId))
				{
					state.selectedKeyId = key.strSceneId;
					result.seekLocalMs = key.iTimeMs;
				}
			}
		}

		ImGui::EndListBox();
	}

	selected = std::ranges::find(row.cue.Keyframes, state.selectedKeyId, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::strSceneId);
	index = static_cast<int>(selected - row.cue.Keyframes.begin());
	int time = static_cast<int>(selected->iTimeMs);
	ImGui::BeginDisabled(index == 0);

	if (ImGui::InputInt("Time (ms)", &time))
	{
		result.changed |= Set_KeyTime(row, state.selectedKeyId, static_cast<uint32_t>((std::max)(0, time)));
	}

	int frame = static_cast<int>(std::llround(selected->iTimeMs * state.framesPerSecond / 1000.0));

	if (ImGui::InputInt("Frame", &frame))
	{
		result.changed |= Set_KeyTime(
			row,
			state.selectedKeyId,
			static_cast<uint32_t>(
				(std::clamp)(std::llround((std::max)(0, frame) * 1000.0 / state.framesPerSecond), 0ll, 600000ll)));
	}

	ImGui::EndDisabled();
	result.changed |= ImGui::DragFloat3("Eye", &selected->vEye.x, .01f);
	result.changed |= ImGui::DragFloat3("Look at", &selected->vLookAt.x, .01f);
	result.changed |= ImGui::DragFloat3("Up", &row.upVectors[index].x, .01f);

	if (source)
	{
		if (ImGui::Button("Use free cam pos"))
		{
			VALTAN_CINEMATIC_CAMERA_POSE pose;

			if (source->Capture_FreeCamera(pose, state.validationStatus))
			{
				result.changed |= Set_KeyPose(row, state.selectedKeyId, pose, state.validationStatus);
			}
		}

		ImGui::TextDisabled("Copies Eye, Look at and Up to this key. Time and FOV stay unchanged.");
	}

	result.changed |=
		ImGui::DragFloat(row.horizontalFov ? "FOV X" : "FOV Y", &selected->fFovYDegrees, .1f, 1.01f, 178.99f);
	result.changed |= ImGui::Checkbox("Cut before key", &selected->cutBefore);

	if (ImGui::Button("Seek to key"))
	{
		result.seekLocalMs = selected->iTimeMs;
	}

	ImGui::SameLine();

	if (ImGui::Button("Add key at cursor"))
	{
		result.changed |= Add_Key(row, (std::min)(cursor, row.cue.iDurationMs), state.selectedKeyId);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(index == 0);

	if (ImGui::Button("Delete key"))
	{
		result.changed |= Delete_Key(row, state.selectedKeyId);
	}

	ImGui::EndDisabled();

	if (ImGui::CollapsingHeader("Offset a range"))
	{
		ImGui::InputScalar("From (ms)", ImGuiDataType_U32, &state.rangeStartMs);
		ImGui::InputScalar("Through (ms)", ImGuiDataType_U32, &state.rangeEndMs);
		ImGui::DragFloat3("Position offset", &state.rangeOffset.x, .01f);

		if (ImGui::Button("Offset Eye and Look at"))
		{
			result.changed |= Offset_Range(row, state.rangeStartMs, state.rangeEndMs, state.rangeOffset);
		}
	}

	if (result.changed)
	{
		if (CEffectRecoveryCamera::Validate({row}, state.validationStatus))
		{
			row.source = "PROJECT_TUNED";
			destination = std::move(row);
			state.validationStatus.clear();
		}
		else
		{
			result.changed = false;
		}
	}

	if (!state.validationStatus.empty())
	{
		ImGui::TextWrapped("%s Previous key values were preserved.", state.validationStatus.c_str());
	}

	ImGui::PopID();

	return result;
}

// 호출 위치 · CSequenceCameraEditor::Render
// row.upVectors[index]에 pose.vUp 값을 기록한다.
bool CSequenceCameraEditor::Set_KeyPose(
	EFFECT_CAMERA_ROW& row, const string& id, const VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status)
{
	const auto found = std::ranges::find(row.cue.Keyframes, id, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::strSceneId);

	if (!pose.hasUp || found == row.cue.Keyframes.end() || row.upVectors.size() != row.cue.Keyframes.size())
	{
		status = "Select a valid camera key and capture a complete camera pose.";
		return false;
	}

	const auto index = static_cast<size_t>(found - row.cue.Keyframes.begin());
	auto candidate = row;
	candidate.cue.Keyframes[index].vEye = pose.vEye;
	candidate.cue.Keyframes[index].vLookAt = pose.vLookAt;
	candidate.upVectors[index] = pose.vUp;

	// 판단 1. found->vEye 갱신은 Validate 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!CEffectRecoveryCamera::Validate({candidate}, status))
	{
		return false;
	}

	// Commit only pose fields, keeping selection iterators and all authored timing/lens settings.
	found->vEye = pose.vEye;
	found->vLookAt = pose.vLookAt;
	row.upVectors[index] = pose.vUp;
	status.clear();

	return true;
}

// 호출 위치 · CSequenceCameraEditor::Render
bool CSequenceCameraEditor::Set_KeyTime(EFFECT_CAMERA_ROW& row, const string& id, const uint32_t time)
{
	auto found = std::ranges::find(row.cue.Keyframes, id, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::strSceneId);

	// 판단 1. row.cue.Keyframes에서 strSceneId 값이 id와 일치하는 항목을 찾는다.
	if (found == row.cue.Keyframes.end() || found == row.cue.Keyframes.begin() || time > row.cue.iDurationMs ||
		time <= (found - 1)->iTimeMs || (found + 1 != row.cue.Keyframes.end() && time >= (found + 1)->iTimeMs))
	{
		return false;
	}

	found->iTimeMs = time;

	return true;
}

// 호출 위치 · CSequenceCameraEditor::Render
// next 값이 row.cue.Keyframes.end()와 다른 경우 그리고 next->iTimeMs 값이 time와 같은 경우 false를 반환한다. key.strSceneId 값을 인자 selected에 기록한다.
bool CSequenceCameraEditor::Add_Key(EFFECT_CAMERA_ROW& row, const uint32_t time, string& selected)
{
	if (row.cue.Keyframes.empty() || row.cue.Keyframes.size() >= 4096u || time > row.cue.iDurationMs ||
		row.cue.Keyframes.size() != row.upVectors.size())
	{
		return false;
	}

	const auto next = std::ranges::lower_bound(row.cue.Keyframes, time, {}, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::iTimeMs);

	// 판단 1. sample.modelRelative 갱신에 필요한 row의 조건을 먼저 확인한다. next != row.cue.Keyframes.end() &&
	// next->iTimeMs == time인 경우에는 false를 반환한다.
	if (next != row.cue.Keyframes.end() && next->iTimeMs == time)
	{
		selected = next->strSceneId;
		return false;
	}

	auto sample = row;
	sample.modelRelative = false;
	sample.horizontalFov = false;
	sample.startMs = 0;
	sample.muted = false;
	// Preserve the saved FOV axis; sample the scalar in that axis.
	++sample.cue.iDurationMs;
	float4x4_t identity;

	XMStoreFloat4x4(&identity, XMMatrixIdentity());
	VALTAN_CINEMATIC_CAMERA_POSE pose;
	float3_t up;
	string status;

	if (!CEffectRecoveryCamera::Sample(sample, time, identity, 1.f, pose, up, status))
	{
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_KEYFRAME key;
	key.iTimeMs = time;
	key.vEye = pose.vEye;
	key.vLookAt = pose.vLookAt;
	key.fFovYDegrees = pose.fFovYDegrees;

	for (uint32_t ordinal = 1u;; ++ordinal)
	{
		key.strSceneId = row.id + ".key." + std::to_string(ordinal);

		if ((std::ranges::find(row.cue.Keyframes, key.strSceneId, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::strSceneId) ==
			 row.cue.Keyframes.end()))
		{
			break;
		}
	}

	const auto index = static_cast<size_t>(next - row.cue.Keyframes.begin());
	selected = key.strSceneId;
	row.cue.Keyframes.insert(next, std::move(key));
	row.upVectors.insert(row.upVectors.begin() + index, up);

	return true;
}

// 호출 위치 · CSequenceCameraEditor::Render
bool CSequenceCameraEditor::Delete_Key(EFFECT_CAMERA_ROW& row, const string& id)
{
	const auto found = std::ranges::find(row.cue.Keyframes, id, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::strSceneId);

	// 판단 1. row.cue.Keyframes에서 strSceneId 값이 id와 일치하는 항목을 찾는다.
	if (found == row.cue.Keyframes.end() || found == row.cue.Keyframes.begin() ||
		row.upVectors.size() != row.cue.Keyframes.size())
	{
		return false;
	}

	row.upVectors.erase(row.upVectors.begin() + (found - row.cue.Keyframes.begin()));
	row.cue.Keyframes.erase(found);

	return true;
}

// 호출 위치 · CSequenceCameraEditor::Render
// candidate의 내용을 row로 이동해 보관한다. CEffectRecoveryCamera::Validate에 status를 인자로 전달한다.
bool CSequenceCameraEditor::Offset_Range(
	EFFECT_CAMERA_ROW& row, const uint32_t first, const uint32_t last, const float3_t& offset)
{
	// 판단 1. offset.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (first > last || !std::isfinite(offset.x) || !std::isfinite(offset.y) || !std::isfinite(offset.z))
	{
		return false;
	}

	auto candidate = row;
	bool changed = false;

	for (auto& key : candidate.cue.Keyframes)
	{
		if (key.iTimeMs >= first && key.iTimeMs <= last)
		{
			key.vEye.x += offset.x;
			key.vEye.y += offset.y;
			key.vEye.z += offset.z;
			key.vLookAt.x += offset.x;
			key.vLookAt.y += offset.y;
			key.vLookAt.z += offset.z;
			changed = true;
		}
	}

	string status;

	if (!changed || !CEffectRecoveryCamera::Validate({candidate}, status))
	{
		return false;
	}

	row = std::move(candidate);

	return true;
}

NS_END
