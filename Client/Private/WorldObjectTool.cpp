// 월드 오브젝트와 모션의 리소스·시간·배치를 편집하고 미리보기·저장·게시·서버 재생 요청을 조율한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "ToolProcessRunner.h"
#include "WorldObjectTool.h"
#include "WorldObjectToolEditing.h"
#include "CompositionTimeline.h"
#include "GameInstance.h"
#include "Animation.h"
#include "ActorCatalog.h"
#include "BinaryAsset/WModelDecoder.h"
#include "RuntimeAssetRoot.h"
#include "Level_KoukuSaydonArena.h"
#include "ProjectDataRoot.h"
#include "WorldSequencePlayer.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPatternTestService.h"
#include "Loading_EffectCatalog.h"
#include "Effect_Presentation.h"
#include <cctype>
#include <climits>
#include <cstdio>

NS_BEGIN(Client::WorldObjectToolEditing)

// 정적인 시작/끝 pose는 상세에서 편집한다. 실제 운동 또는 추가 저작 키가 있는 행만 timeline에 노출한다.
// 키/시각/보간은 읽기만 하며, 접거나 숨기는 UI 판단이 저장 데이터나 preview를 바꾸지 않는다.
bool Has_ObjectTransformKeys(const WORLD_SEQUENCE_TRACK& track)
{
	// 판단 1. Append_ObjectTimelineLabels에서 이 반환값을 받으면 labels.push_back 단계를 실행한다.
	if (track.keys.size() > 2u)
	{
		return true;
	}

	if (track.keys.size() < 2u)
	{
		return false;
	}

	const auto& first = track.keys.front();
	const auto& last = track.keys.back();

	return first.positionOffset.x != last.positionOffset.x || first.positionOffset.y != last.positionOffset.y ||
		   first.positionOffset.z != last.positionOffset.z || first.rotationQuaternion.x != last.rotationQuaternion.x ||
		   first.rotationQuaternion.y != last.rotationQuaternion.y ||
		   first.rotationQuaternion.z != last.rotationQuaternion.z ||
		   first.rotationQuaternion.w != last.rotationQuaternion.w ||
		   first.scaleMultiplier.x != last.scaleMultiplier.x || first.scaleMultiplier.y != last.scaleMultiplier.y ||
		   first.scaleMultiplier.z != last.scaleMultiplier.z || first.visible != last.visible;
}

// 두 timeline 호출자가 표시할 이름을 모아 현재 font로 측정한다. 저장된 slot/시간은 변경하지 않는다.
void Append_ObjectTimelineLabels(const WORLD_SEQUENCE_TEMPLATE& sequence, vector<string>& labels)
{
	// 판단 1. labels에 넣을 값은 sequence.tracks의 각 항목에서 가져온다.
	for (const auto& row : sequence.tracks)
	{
		if (Has_ObjectTransformKeys(row))
		{
			labels.push_back("Transform / " + row.slotId);
		}
	}

	for (const auto& row : sequence.animationTracks)
	{
		labels.push_back("Animation / " + row.slotId);
	}

	for (const auto& row : sequence.effectTracks)
	{
		labels.push_back("Effect / " + row.slotId);
	}

	for (const auto& row : sequence.colliderTracks)
	{
		labels.push_back("Collider / " + row.slotId);
	}
}

float ObjectTimelineLabelWidth(const vector<string>& labels)
{
	vector<const char*> names;
	names.reserve(labels.size());

	// 판단 1. names에 넣을 값은 labels의 각 항목에서 가져온다.
	for (const auto& label : labels)
	{
		names.push_back(label.c_str());
	}

	// 공용 이름 폭에 현재 font 기준 화살표 영역을 더한다. DPI는 font에 이미 반영되어 있다.
	return CompositionTimeline::GetCompactLabelWidth(names.data(), names.size()) +
		   (std::max)(16.f, ImGui::GetFontSize());
}

// 화살표는 접기만, 이름은 선택만 처리한다. 호출자는 반환값으로 기존 Detail 선택 경로를 사용한다.
bool Draw_ObjectTrackFold(
	const char* id,
	const ImVec2 origin,
	const float labelWidth,
	const float rowHeight,
	const char* label,
	bool& open,
	const ImU32 color,
	const bool selected)
{
	// 판단 1. 두 hit 영역을 분리하여 행을 선택할 때 열림 상태나 저작 문서가 바뀌지 않게 한다.
	auto* draw = ImGui::GetWindowDrawList();
	const float arrowWidth = (std::max)(16.f, ImGui::GetFontSize());

	if (selected)
	{
		draw->AddRectFilled(origin, ImVec2(origin.x + labelWidth, origin.y + rowHeight), IM_COL32(67, 79, 99, 255));
	}

	ImGui::PushID(id);
	ImGui::SetCursorScreenPos(origin);
	ImGui::InvisibleButton("Fold", ImVec2(arrowWidth, rowHeight));

	if (ImGui::IsItemClicked())
	{
		open = !open;
	}

	const ImVec2 center(origin.x + arrowWidth * .5f, origin.y + rowHeight * .5f);
	const float radius = (std::min)(arrowWidth * .25f, rowHeight * .2f);

	if (open)
	{
		draw->AddTriangleFilled(
			ImVec2(center.x - radius, center.y - radius * .5f),
			ImVec2(center.x + radius, center.y - radius * .5f),
			ImVec2(center.x, center.y + radius * .75f),
			color);
	}
	else
	{
		draw->AddTriangleFilled(
			ImVec2(center.x - radius * .5f, center.y - radius),
			ImVec2(center.x + radius * .75f, center.y),
			ImVec2(center.x - radius * .5f, center.y + radius),
			color);
	}

	ImGui::SetCursorScreenPos(ImVec2(origin.x + arrowWidth, origin.y));
	ImGui::InvisibleButton("Label", ImVec2((std::max)(1.f, labelWidth - arrowWidth), rowHeight));

	const bool clicked = ImGui::IsItemClicked();
	draw->PushClipRect(
		ImVec2(origin.x + arrowWidth, origin.y),
		ImVec2(origin.x + labelWidth - 4.f, origin.y + rowHeight),
		true);
	draw->AddText(
		ImVec2(origin.x + arrowWidth + 4.f, origin.y + (rowHeight - ImGui::GetTextLineHeight()) * .5f),
		color,
		label);
	draw->PopClipRect();
	ImGui::PopID();

	return clicked;
}

// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool ReadSource(const std::filesystem::path& path, string& bytes, string& status, const bool optional)
{
	error_code error;

	// 판단 1. 선택 소스 파일이 없는 경우와 파일을 열거나 읽는 도중 실패한 경우를 구별한다. 실제 파일이 있으면 길이와 읽기 결과도 검사한다.
	if (optional && !std::filesystem::exists(path, error) && !error)
	{
		bytes.clear();
		return true;
	}

	const auto size = std::filesystem::file_size(path, error);

	if (error || size > 64u * 1024u * 1024u)
	{
		status = "Cannot read bounded authoring source: " + path.string();
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Cannot open source: " + path.string();
		return false;
	}

	bytes.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

	if (input.bad() || bytes.size() != size)
	{
		status = "Source changed or failed while reading: " + path.string();
		return false;
	}

	return true;
}

// 영문 대문자를 소문자로 바꿔 이름의 대소문자 차이 없이 비교할 수 있게 한다.
string Lower(string text)
{
	std::transform(
		text.begin(),
		text.end(),
		text.begin(),
		[](unsigned char c)
		{
			return static_cast<char>(std::tolower(c));
		});
	return text;
}

// text 값을 인자 value에 기록한다.
bool EditText(const char* label, string& value, const size_t maxBytes)
{
	char text[1024]{};
	std::snprintf(text, sizeof(text), "%s", value.c_str());

	if (!ImGui::InputText(label, text, (std::min)(sizeof(text), maxBytes + 1)))
	{
		return false;
	}

	value = text;

	return true;
}

bool EditUInt(const char* label, uint32_t& value, const int maximum, const int minimum)
{
	int number = static_cast<int>((std::min)(value, static_cast<uint32_t>(INT_MAX)));

	// 판단 1. 부호 없는 값을 ImGui 정수 드래그 컨트롤에 맞춰 편집하고 실제 사용자 변경이 있을 때만 출력에 반영한다.
	if (!ImGui::DragInt(label, &number, 1.f, minimum, maximum, "%d", ImGuiSliderFlags_AlwaysClamp))
	{
		return false;
	}

	value = static_cast<uint32_t>((std::clamp)(number, minimum, maximum));

	return true;
}

// 직접 호출 · CWorldObjectTool::Render_ObjectDetail
// motionEnd의 Client::WORLD_SEQUENCE_MOTION_END::STOP 분기는 "Stop"로 대응한다. 별도 분기가 없는 값은 "Unknown"를 반환한다.
const char* MotionEndLabel(const Client::WORLD_SEQUENCE_MOTION_END motionEnd)
{
	// 판단 1. motionEnd의 각 값에 대응하는 문자열을 여기서 선택한다. Client::WORLD_SEQUENCE_MOTION_END::STOP에는 "Stop"이 대응한다.
	switch (motionEnd)
	{
	case Client::WORLD_SEQUENCE_MOTION_END::STOP:
		return "Stop";
	case Client::WORLD_SEQUENCE_MOTION_END::HOLD:
		return "Hold Last Pose";
	case Client::WORLD_SEQUENCE_MOTION_END::LOOP:
		return "Loop";
	case Client::WORLD_SEQUENCE_MOTION_END::NEXT:
		return "Play Motion";
	default:
		return "Unknown";
	}
}

// pitch를 라디안에서 도로 변환해 이 단계의 회전 계산에 사용한다.
float3_t QuaternionEuler(const float4_t& q)
{
	float4x4_t matrix;

	XMStoreFloat4x4(&matrix, XMMatrixRotationQuaternion(XMQuaternionNormalize(XMLoadFloat4(&q))));

	const float pitch = std::asin((std::clamp)(-matrix._32, -1.f, 1.f));
	const float cosine = std::cos(pitch);
	const float yaw =
		std::abs(cosine) > .001f ? std::atan2(matrix._31, matrix._33) : std::atan2(-matrix._13, matrix._11);
	const float roll = std::abs(cosine) > .001f ? std::atan2(matrix._12, matrix._22) : 0.f;

	return {XMConvertToDegrees(pitch), XMConvertToDegrees(yaw), XMConvertToDegrees(roll)};
}

NS_BEGIN(ObjectTravel)

// 두 월드 오브젝트 좌표의 세 성분이 각각 허용 오차 안에 들어가는지 검사한다.
bool Near(const float3_t& a, const float3_t& b)
{
	return std::abs(a.x - b.x) <= .00001f && std::abs(a.y - b.y) <= .00001f && std::abs(a.z - b.z) <= .00001f;
}
// 정규화한 회전 쿼터니언의 내적 절댓값을 비교해 부호가 반대여도 같은 회전으로 판정한다.
bool SameRotation(const float4_t& a, const float4_t& b)
{
	return std::abs(XMVectorGetX(
			   XMVector4Dot(XMQuaternionNormalize(XMLoadFloat4(&a)), XMQuaternionNormalize(XMLoadFloat4(&b))))) >=
		   .999999f;
}
// v.x, v.y, v.z에 NaN·무한대가 없는지 허용 범위와 함께 검사한다.
bool Bounded(const float3_t& v)
{
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::abs(v.x) <= 100000.f &&
		   std::abs(v.y) <= 100000.f && std::abs(v.z) <= 100000.f;
}
float Distance(const float3_t& a, const float3_t& b)
{
	return XMVectorGetX(XMVector3Length(XMLoadFloat3(&b) - XMLoadFloat3(&a)));
}
// degrees.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
float4_t Facing(const float3_t& degrees)
{
	float4_t result;

	XMStoreFloat4(
		&result,
		XMQuaternionRotationRollPitchYaw(
			XMConvertToRadians(degrees.x),
			XMConvertToRadians(degrees.y),
			XMConvertToRadians(degrees.z)));

	return result;
}
// arrival 값이 0u와 같은 경우 또는 arrival 값이 edit.lifetimeMs 초과인 경우 false를 반환한다.
bool Arrival(const WORLD_OBJECT_TRAVEL_DRAFT& edit, uint32_t& arrival, string& status)
{
	const double distance = Distance(edit.start, edit.end);

	// 판단 1. edit.speed가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Bounded(edit.start) || !Bounded(edit.end) || !Bounded(edit.initialFacing) || !Bounded(edit.finalFacing) ||
		!std::isfinite(edit.speed) || edit.speed <= 0.f || edit.speed > 100000.f || !edit.lifetimeMs ||
		edit.lifetimeMs > CWorldSequenceDocument::MAX_DURATION_MS)
	{
		status = "Travel positions, facing, positive speed or Individual Lifetime are invalid.";
		return false;
	}

	const double ms = distance > 0.0 ? distance * 1000.0 / edit.speed : edit.lifetimeMs;

	if (!std::isfinite(ms) || ms > edit.lifetimeMs + .5 || ms < .5)
	{
		status = "Arrival must fit Individual Lifetime and last at least 1 ms. Increase speed or Lifetime.";
		return false;
	}

	arrival = static_cast<uint32_t>(std::llround(ms));

	if (arrival == 0u || arrival > edit.lifetimeMs)
	{
		status = "Rounded arrival must fit Individual Lifetime.";
		return false;
	}

	return true;
}
bool Build(
	const WORLD_SEQUENCE_TEMPLATE& source,
	const WORLD_OBJECT_TRAVEL_DRAFT& edit,
	WORLD_SEQUENCE_TEMPLATE& output,
	string& status)
{
	uint32_t arrival = 0u;

	// 판단 1. .keys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!Arrival(edit, arrival, status) || source.tracks.size() != 1u || source.tracks.front().keys.empty())
	{
		return false;
	}

	const uint64_t duration =
		uint64_t(edit.lifetimeMs) + (source.effectTracks.empty() ? source.objectMotion.LastEmissionDelayMs() : 0u);

	if (duration > CWorldSequenceDocument::MAX_DURATION_MS ||
		duration + (source.effectTracks.empty() ? 0u : source.objectMotion.LastEmissionDelayMs()) >
			CWorldSequenceDocument::MAX_DURATION_MS)
	{
		status = "Individual Lifetime plus the last emission delay exceeds the 600-second Motion limit.";
		return false;
	}

	auto candidate = source;
	candidate.durationMs = static_cast<uint32_t>(duration);
	candidate.interpolation = WORLD_SEQUENCE_INTERPOLATION::LINEAR;
	candidate.objectMotion.velocity = {};

	const auto scale = source.tracks.front().keys.front().scaleMultiplier;
	const auto initial = Facing(edit.initialFacing), final = Facing(edit.finalFacing);
	auto& keys = candidate.tracks.front().keys;
	keys.clear();
	set<uint32_t> times{0u, arrival, edit.lifetimeMs, candidate.durationMs};

	// 판단 2. keys에 넣을 값은 times의 각 항목에서 가져온다.
	for (const auto time : times)
	{
		WORLD_SEQUENCE_TRANSFORM_KEY key;
		key.timeMs = time;
		key.positionOffset = time == 0u ? edit.start : edit.end;
		key.rotationQuaternion = time == 0u ? initial : final;
		key.scaleMultiplier = scale;
		key.visible = time < (edit.despawnAtEndpoint ? arrival : edit.lifetimeMs);
		keys.push_back(key);
	}

	output = std::move(candidate);

	return true;
}
bool Read(const WORLD_SEQUENCE_TEMPLATE& sequence, bool convert, WORLD_OBJECT_TRAVEL_DRAFT& output, string& status)
{
	const auto& motion = sequence.objectMotion;

	if (sequence.tracks.size() != 1u || !sequence.animationTracks.empty() || sequence.tracks.front().keys.size() < 2u ||
		!Near(motion.acceleration, {}) || !Near(motion.revolutionDegreesPerSecond, {}) ||
		!Near(motion.revolutionOffset, {}) || !Near(motion.spawnHalfExtents, {}) || motion.spreadDegrees != 0.f)
	{
		status =
			"Travel requires one straight Transform track without animation, acceleration, orbit or random spread. Existing keys remain available below.";
		return false;
	}

	const auto& keys = sequence.tracks.front().keys;
	const auto& first = keys.front();
	const auto& last = keys.back();
	WORLD_OBJECT_TRAVEL_DRAFT edit;
	edit.start = first.positionOffset;
	edit.end = last.positionOffset;
	edit.initialFacing = QuaternionEuler(first.rotationQuaternion);
	edit.finalFacing = QuaternionEuler(last.rotationQuaternion);

	if (convert)
	{
		if (keys.size() != 2u || !first.visible || !last.visible || !Near(first.positionOffset, last.positionOffset) ||
			!Near(first.scaleMultiplier, last.scaleMultiplier) ||
			!SameRotation(first.rotationQuaternion, last.rotationQuaternion))
		{
			status =
				"Convert to Travel only accepts two unchanged pose keys and constant velocity. Complex motion is preserved.";
			return false;
		}

		edit.lifetimeMs = sequence.durationMs;
		XMStoreFloat3(
			&edit.end,
			XMLoadFloat3(&edit.start) + XMLoadFloat3(&motion.velocity) * (edit.lifetimeMs * .001f));
		edit.speed = Distance({}, motion.velocity);

		if (edit.speed == 0.f)
		{
			edit.speed = .001f;
		}

		edit.conversion = true;
	}
	else
	{
		const uint32_t delay = sequence.effectTracks.empty() ? motion.LastEmissionDelayMs() : 0u;

		if (sequence.interpolation != WORLD_SEQUENCE_INTERPOLATION::LINEAR || !Near(motion.velocity, {}) ||
			keys.size() > 4u || sequence.durationMs <= delay || !first.visible || last.visible)
		{
			status =
				"This Motion is not a saved straight Travel curve. Convert a constant-velocity motion or continue with Advanced keys.";
			return false;
		}

		edit.lifetimeMs = sequence.durationMs - delay;

		const auto end = std::find_if(
			keys.begin() + 1,
			keys.end(),
			[&](const auto& key)
			{
				return Near(key.positionOffset, last.positionOffset) &&
					   SameRotation(key.rotationQuaternion, last.rotationQuaternion);
			});

		if (end == keys.end() || end->timeMs > edit.lifetimeMs)
		{
			return false;
		}

		edit.speed = Distance(edit.start, edit.end) / (end->timeMs * .001f);

		if (edit.speed == 0.f)
		{
			edit.speed = .001f;
		}

		edit.despawnAtEndpoint = end->timeMs < edit.lifetimeMs && !end->visible;
	}

	WORLD_SEQUENCE_TEMPLATE expected;

	// 판단 1. output 갱신은 Build 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Build(sequence, edit, expected, status))
	{
		return false;
	}

	if (!convert)
	{
		const auto& generated = expected.tracks.front().keys;

		if (generated.size() != keys.size())
		{
			return false;
		}

		for (size_t i = 0; i < keys.size(); ++i)
		{
			if (generated[i].timeMs != keys[i].timeMs || generated[i].visible != keys[i].visible ||
				!Near(generated[i].positionOffset, keys[i].positionOffset) ||
				!Near(generated[i].scaleMultiplier, keys[i].scaleMultiplier) ||
				!SameRotation(generated[i].rotationQuaternion, keys[i].rotationQuaternion))
			{
				return false;
			}
		}
	}

	output = std::move(edit);

	return true;
}
bool ApplyRadialOffset(
	const WORLD_SEQUENCE_OBJECT_MOTION& source, float delta, WORLD_SEQUENCE_OBJECT_MOTION& output, string& status)
{
	// 판단 1. delta가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(delta) || source.emissions.empty() || std::abs(source.revolutionDegreesPerSecond.x) > .00001f ||
		std::abs(source.revolutionDegreesPerSecond.z) > .00001f)
	{
		status = "Radial offset requires finite metres and authored horizontal circular emission rows.";
		return false;
	}

	auto candidate = source;
	const auto shift = [&](float3_t& offset)
	{
		const float radius = std::hypot(offset.x, offset.z), next = radius + delta;

		if (!Bounded(offset) || !std::isfinite(radius) || radius <= .000001f || !std::isfinite(next) ||
			next <= .000001f)
		{
			return false;
		}

		offset.x *= next / radius;
		offset.z *= next / radius;
		return Bounded(offset);
	};

	if (!shift(candidate.revolutionOffset))
	{
		status = "Orbit radius must remain positive; existing spacing preserved.";
		return false;
	}

	for (auto& row : candidate.emissions)
	{
		if (!shift(row.positionOffset))
		{
			status = "Every emission radius must remain positive; existing spacing preserved.";
			return false;
		}
	}

	output = std::move(candidate);

	return true;
}
NS_END

// path, reopened, status를 ReadSource에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool WriteAuthoringStage(const std::filesystem::path& path, const string& bytes, string& status)
{
	ofstream output(path, std::ios::binary | std::ios::trunc);

	if (!output || !output.write(bytes.data(), static_cast<std::streamsize>(bytes.size())) || !output.flush())
	{
		status = "Cannot stage linked authoring file: " + path.string();
		return false;
	}

	output.close();
	string reopened;

	return ReadSource(path, reopened, status) && reopened == bytes;
}

// write.stagedPath에 준비한 파일을 write.path 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool CommitAuthoringWrites(vector<LinkedAuthoringWrite>& writes, bool& preserveRecovery, string& status)
{
	preserveRecovery = false;

	for (const auto& write : writes)
	{
		string current;

		// 판단 1. ReadSource도 current를 사용하므로 먼저 ReadSource의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!ReadSource(write.path, current, status) || current != write.before)
		{
			status = "Linked authoring source changed during Save; existing edits preserved: " + write.path.string();
			return false;
		}
	}

	for (auto& write : writes)
	{
		string current;
		const bool fresh = ReadSource(write.path, current, status) && current == write.before;

		if (!fresh || !MoveFileExW(
						  write.stagedPath.c_str(),
						  write.path.c_str(),
						  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			const string reason =
				fresh ? "Linked authoring replacement failed." : "Linked source changed before replacement.";
			bool restored = true;

			for (auto undo = writes.rbegin(); undo != writes.rend(); ++undo)
			{
				if (!undo->committed)
				{
					continue;
				}

				string actual;

				if (!ReadSource(undo->path, actual, status) || actual != undo->after ||
					!MoveFileExW(
						undo->rollbackPath.c_str(),
						undo->path.c_str(),
						MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				{
					restored = false;
				}
			}

			preserveRecovery = !restored;
			status =
				reason +
				(restored
					 ? " Previous sources restored; draft preserved."
					 : " Concurrent source edits were preserved; rollback files remain for recovery. Reload before saving again.");
			return false;
		}

		write.committed = true;
	}

	return true;
}

// document.Worlds에서 strWorldId 값이 worldBox.strWorldId와 일치하는 항목을 찾는다.
bool SynchronizeEmissionReferences(
	Client::KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const Client::CWorldSequenceDocument& previous,
	const Client::CWorldSequenceDocument& edited,
	const map<string, vector<uint32_t>>& provenance,
	const set<string>& editedMotions,
	bool& hasReferences,
	string& status)
{
	const auto fail = [&](const string& reason)
	{
		status = "Object Save preserved all sources: " + reason;
		return false;
	};

	// Result/Contact motions and NEXT chains are consumers even when no WORLD
	// box names that Motion directly. Their existing runtime owns one object.
	const auto registerMotion = [&](const string& firstId, bool singleObject)
	{
		vector<string> pending{firstId};
		set<string> seen;

		// 판단 1. pending에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
		while (!pending.empty())
		{
			const auto id = pending.back();
			pending.pop_back();

			// 판단 1-1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (id.empty() || !seen.insert(id).second)
			{
				continue;
			}

			const auto* before = previous.Find_Instance(id);
			const auto* after = edited.Find_Instance(id);

			if (before && editedMotions.contains(before->templateId))
			{
				hasReferences = true;

				const auto* motion = after ? edited.Find_Template(after->templateId) : nullptr;

				if (!after || !after->enabled || !motion)
				{
					return fail("a Logic/World Motion was removed or disabled: " + id);
				}

				if (singleObject && motion->objectMotion.EmissionCount() != 1u)
				{
					return fail(
						"Logic motion changes require Count 1: " + id + ". Keep each target as its own WORLD box.");
				}
			}

			// 판단 1-2. pending에 넣을 값은 {before, after}의 각 항목에서 가져온다.
			for (const auto* instance : {before, after})
			{
				if (instance && instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
				{
					pending.push_back(instance->nextMotionId);
				}
			}
		}

		return true;
	};
	const auto registerContactTarget = [&](const string& occurrenceId)
	{
		for (const auto& pattern : document.Patterns)
		{
			for (const auto& box : pattern.WorldOccurrences)
			{
				if (box.strOccurrenceId == occurrenceId)
				{
					for (const auto& world : document.Worlds)
					{
						if (world.strWorldId == box.strWorldId && !registerMotion(world.strSequenceInstanceId, true))
						{
							return false;
						}
					}
				}
			}
		}

		return true;
	};

	for (const auto& logic : document.Logics)
	{
		for (const auto& target : logic.BossMovement.TargetWorldOccurrenceIds)
		{
			if (!registerContactTarget(target))
			{
				return false;
			}
		}

		if (!registerMotion(logic.Region.strWorldSequenceInstanceId, false) ||
			!registerMotion(logic.Attachment.strTargetWorldInstanceId, true) ||
			!registerMotion(logic.Attachment.strMotionInstanceId, true))
		{
			return false;
		}

		for (const auto& contact : logic.Contact.ContactMotions)
		{
			if (!registerMotion(contact.strMotionInstanceId, true) ||
				!registerContactTarget(contact.strTargetWorldOccurrenceId))
			{
				return false;
			}
		}
	}

	for (const auto& world : document.Worlds)
	{
		if (!registerMotion(world.strSequenceInstanceId, false))
		{
			return false;
		}
	}

	for (auto& pattern : document.Patterns)
	{
		if (!pattern.strLoadError.empty())
		{
			for (const auto& world : document.Worlds)
			{
				if (const auto* instance = previous.Find_Instance(world.strSequenceInstanceId);
					instance && editedMotions.contains(instance->templateId) &&
					pattern.strPreservedJson.find(world.strWorldId) != string::npos)
				{
					return fail("repair referenced Pattern " + pattern.strPatternId + " before editing its Motion.");
				}
			}
		}

		// 판단 2. origins에 넣을 값은 pattern.WorldOccurrences의 각 항목에서 가져온다.
		for (const auto& worldBox : pattern.WorldOccurrences)
		{
			const auto world = std::find_if(
				document.Worlds.begin(),
				document.Worlds.end(),
				[&](const auto& row)
				{
					return row.strWorldId == worldBox.strWorldId;
				});

			// 판단 2-1. document.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (world == document.Worlds.end())
			{
				continue;
			}

			const auto* beforeInstance = previous.Find_Instance(world->strSequenceInstanceId);
			const auto* afterInstance = edited.Find_Instance(world->strSequenceInstanceId);

			// 판단 2-2. beforeInstance의 멤버 templateId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!beforeInstance || !editedMotions.contains(beforeInstance->templateId))
			{
				continue;
			}

			hasReferences = true;

			if (!pattern.strLoadError.empty())
			{
				return fail("repair referenced Pattern " + pattern.strPatternId + " before editing its Motion.");
			}

			const auto* before = previous.Find_Template(beforeInstance->templateId);
			const auto* after = afterInstance ? edited.Find_Template(afterInstance->templateId) : nullptr;

			if (!before || !after)
			{
				return fail("a referenced Motion was removed: " + world->strSequenceInstanceId);
			}

			const auto& oldMotion = before->objectMotion;
			const auto& newMotion = after->objectMotion;
			vector<uint32_t> origins;

			if (const auto found = provenance.find(after->sequenceId); found != provenance.end())
			{
				origins = found->second;
			}
			else
			{
				for (uint32_t row = 0; row < newMotion.EmissionCount(); ++row)
				{
					origins.push_back(row);
				}
			}

			const auto belongs = [&](const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box)
			{
				if (box.Anchor.strAnchorKind != "WORLD" || box.Anchor.strWorldId != worldBox.strWorldId)
				{
					return false;
				}

				if (!box.Anchor.strWorldOccurrenceId.empty())
				{
					return box.Anchor.strWorldOccurrenceId == worldBox.strOccurrenceId;
				}

				return std::count_if(
						   pattern.WorldOccurrences.begin(),
						   pattern.WorldOccurrences.end(),
						   [&](const auto& other)
						   {
							   return other.strWorldId == worldBox.strWorldId;
						   }) == 1;
			};
			const auto isCollider = [&](const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box)
			{
				const auto resource = std::find_if(
					document.PresentationResources.begin(),
					document.PresentationResources.end(),
					[&](const auto& row)
					{
						return row.strResourceId == box.strResourceId;
					});

				return resource != document.PresentationResources.end() &&
					   resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
			};

			if (std::count_if(
					pattern.WorldOccurrences.begin(),
					pattern.WorldOccurrences.end(),
					[&](const auto& other)
					{
						return other.strWorldId == worldBox.strWorldId;
					}) != 1 &&
				std::any_of(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& box)
					{
						return box.Anchor.strAnchorKind == "WORLD" && box.Anchor.strWorldId == worldBox.strWorldId &&
							   box.Anchor.strWorldOccurrenceId.empty() && isCollider(box);
					}))
			{
				return fail(
					"Collider has an ambiguous WORLD occurrence. Select its exact Object box in Composition first.");
			}

			// Ordinal provenance is consumed only by linked Collider/Logic rows.
			// A restored emission with no such rows is an ordinary authoring edit.
			if (std::none_of(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& box)
					{
						return belongs(box) && isCollider(box);
					}))
			{
				continue;
			}

			if (origins.size() != newMotion.EmissionCount() || std::any_of(
																   origins.begin(),
																   origins.end(),
																   [&](uint32_t row)
																   {
																	   return row >= oldMotion.EmissionCount();
																   }))
			{
				return fail("emission provenance is invalid for " + after->displayName + ". Reload the Object source.");
			}

			vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> nextColliders;
			map<pair<string, uint32_t>, string> linkedLogics;
			set<string> removedLogicCandidates;
			const auto originalLogics = pattern.LogicOccurrences;
			const auto shiftStart = [&](uint32_t start, int64_t shift, uint32_t& out)
			{
				const int64_t result = int64_t(start) + shift;

				if (result < 0 || result > CWorldSequenceDocument::MAX_DURATION_MS)
				{
					return false;
				}

				out = static_cast<uint32_t>(result);
				return true;
			};

			// 판단 2-3. nextColliders에 넣을 값은 pattern.PresentationOccurrences의 각 항목에서 가져온다.
			for (const auto& source : pattern.PresentationOccurrences)
			{
				if (!belongs(source) || !isCollider(source))
				{
					nextColliders.push_back(source);
					continue;
				}

				if (source.Anchor.iWorldEmissionIndex >= oldMotion.EmissionCount())
				{
					return fail("Collider names an absent original emission: " + source.strOccurrenceId);
				}

				if (newMotion.emissions.empty() && newMotion.EmissionCount() != 1u)
				{
					return fail(
						"WORLD Collider groups need authored emission rows. Use Group Layout / Resize Group before saving.");
				}

				vector<uint32_t> targets;

				for (uint32_t row = 0; row < origins.size(); ++row)
				{
					if (origins[row] == source.Anchor.iWorldEmissionIndex)
					{
						targets.push_back(row);
					}
				}

				if (targets.empty())
				{
					if (!source.Anchor.strLogicOccurrenceId.empty())
					{
						removedLogicCandidates.insert(source.Anchor.strLogicOccurrenceId);
					}

					continue;
				}

				for (size_t copyIndex = 0; copyIndex < targets.size(); ++copyIndex)
				{
					const auto target = targets[copyIndex];
					const double rate = worldBox.fPlaybackSpeed;

					// 판단 2-3-1. rate는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
					if (!std::isfinite(rate) || rate <= 0. || beforeInstance->playbackSpeed <= 0.f ||
						afterInstance->playbackSpeed <= 0.f)
					{
						return fail("WORLD playback speed is invalid.");
					}

					const double delta = (double(newMotion.EmissionDelayMs(target)) / afterInstance->playbackSpeed -
										  double(oldMotion.EmissionDelayMs(source.Anchor.iWorldEmissionIndex)) /
											  beforeInstance->playbackSpeed) /
										 rate;

					if (!std::isfinite(delta) || std::abs(delta) > CWorldSequenceDocument::MAX_DURATION_MS)
					{
						return fail("emission time change is outside the timeline limit.");
					}

					const int64_t shift = std::llround(delta);
					auto collider = source;
					collider.Anchor.iWorldEmissionIndex = target;

					if (!shiftStart(source.iStartMs, shift, collider.iStartMs))
					{
						return fail(
							"emission delay moves Collider before zero or beyond the timeline: " +
							source.strOccurrenceId);
					}

					if (collider.iStartMs < worldBox.iStartMs || uint64_t(collider.iStartMs) + collider.iDurationMs >
																	 uint64_t(worldBox.iStartMs) + worldBox.iDurationMs)
					{
						return fail(
							"emission delay moves Collider outside its WORLD box lifetime: " + source.strOccurrenceId +
							". Extend that WORLD box in Composition first.");
					}

					if (copyIndex)
					{
						do
						{
							if (pattern.iNextPresentationOccurrenceOrdinal == UINT32_MAX)
							{
								return fail("Collider identity range is exhausted.");
							}

							collider.strOccurrenceId = pattern.strPatternId + ".presentation." +
													   std::to_string(pattern.iNextPresentationOccurrenceOrdinal++);
						} while (std::any_of(
									 pattern.PresentationOccurrences.begin(),
									 pattern.PresentationOccurrences.end(),
									 [&](const auto& row)
									 {
										 return row.strOccurrenceId == collider.strOccurrenceId;
									 }) ||
								 std::any_of(
									 nextColliders.begin(),
									 nextColliders.end(),
									 [&](const auto& row)
									 {
										 return row.strOccurrenceId == collider.strOccurrenceId;
									 }));
					}

					if (!source.Anchor.strLogicOccurrenceId.empty())
					{
						const auto key = std::make_pair(source.Anchor.strLogicOccurrenceId, target);

						if (const auto linked = linkedLogics.find(key); linked != linkedLogics.end())
						{
							collider.Anchor.strLogicOccurrenceId = linked->second;
						}
						else
						{
							const auto logic = std::find_if(
								originalLogics.begin(),
								originalLogics.end(),
								[&](const auto& row)
								{
									return row.strOccurrenceId == source.Anchor.strLogicOccurrenceId;
								});

							if (logic == originalLogics.end())
							{
								return fail("Collider Logic is missing: " + source.Anchor.strLogicOccurrenceId);
							}

							if (copyIndex || shift)
							{
								const bool mixed = std::any_of(
									pattern.PresentationOccurrences.begin(),
									pattern.PresentationOccurrences.end(),
									[&](const auto& row)
									{
										return row.Anchor.strLogicOccurrenceId == source.Anchor.strLogicOccurrenceId &&
											   (!belongs(row) || !isCollider(row) ||
												row.Anchor.iWorldEmissionIndex != source.Anchor.iWorldEmissionIndex);
									});
								const bool held = !logic->strHoldLogicOccurrenceId.empty() ||
												  std::any_of(
													  originalLogics.begin(),
													  originalLogics.end(),
													  [&](const auto& row)
													  {
														  return row.strHoldLogicOccurrenceId == logic->strOccurrenceId;
													  }) ||
												  std::any_of(
													  document.Logics.begin(),
													  document.Logics.end(),
													  [&](const auto& row)
													  {
														  return row.BossMovement.strTargetLogicOccurrenceId ==
																 logic->strOccurrenceId;
													  });

								if (mixed || held)
								{
									return fail(
										"Motion row shares a Logic dependency with another row or hold/result target: " +
										logic->strOccurrenceId +
										". Separate that Logic in Composition before changing this row's count or delay.");
								}
							}

							auto nextLogic = *logic;

							if (!shiftStart(logic->iStartMs, shift, nextLogic.iStartMs))
							{
								return fail("emission delay moves Logic outside the timeline.");
							}

							if (copyIndex)
							{
								do
								{
									if (pattern.iNextLogicOccurrenceOrdinal == UINT32_MAX)
									{
										return fail("Logic identity range is exhausted.");
									}

									nextLogic.strOccurrenceId = pattern.strPatternId + ".logic." +
																std::to_string(pattern.iNextLogicOccurrenceOrdinal++);
								} while (std::any_of(
									pattern.LogicOccurrences.begin(),
									pattern.LogicOccurrences.end(),
									[&](const auto& row)
									{
										return row.strOccurrenceId == nextLogic.strOccurrenceId;
									}));

								pattern.LogicOccurrences.push_back(nextLogic);
							}
							else
							{
								for (auto& row : pattern.LogicOccurrences)
								{
									if (row.strOccurrenceId == nextLogic.strOccurrenceId)
									{
										row = nextLogic;
										break;
									}
								}
							}

							collider.Anchor.strLogicOccurrenceId = nextLogic.strOccurrenceId;
							linkedLogics.emplace(key, nextLogic.strOccurrenceId);
						}
					}

					nextColliders.push_back(std::move(collider));
				}
			}

			pattern.PresentationOccurrences = std::move(nextColliders);

			// 판단 2-4. removedLogicCandidates에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
			for (const auto& id : removedLogicCandidates)
			{
				if (std::any_of(
						pattern.PresentationOccurrences.begin(),
						pattern.PresentationOccurrences.end(),
						[&](const auto& row)
						{
							return row.Anchor.strLogicOccurrenceId == id;
						}))
				{
					continue;
				}

				if (std::any_of(
						pattern.LogicOccurrences.begin(),
						pattern.LogicOccurrences.end(),
						[&](const auto& row)
						{
							return row.strHoldLogicOccurrenceId == id;
						}) ||
					std::any_of(
						document.Logics.begin(),
						document.Logics.end(),
						[&](const auto& row)
						{
							return row.BossMovement.strTargetLogicOccurrenceId == id;
						}))
				{
					return fail(
						"deleted emission owns a Logic used by a hold/result target: " + id +
						". Reconnect it in Composition first.");
				}

				std::erase_if(
					pattern.LogicOccurrences,
					[&](const auto& row)
					{
						return row.strOccurrenceId == id;
					});
			}
		}
	}

	return true;
}

// span가 유한하지 않은 경우 false를 반환한다.
bool ResolveTransferredEffectDuration(
	const string& resourceKind, const string& resourceId, uint32_t& durationMs, string& status)
{
	if (resourceKind != "V1_EFFECT" && resourceKind != "GROUP" && resourceKind != "LEAF")
	{
		status = "The effect resource kind is not supported by Object Motions.";
		return false;
	}

	const auto kind = resourceKind == "GROUP" ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF;
	double span = 0.;

	if (resourceKind == "V1_EFFECT")
	{
		const auto document = CEffectCatalog::Find(resourceId);

		// 판단 1. document의 멤버 Elements에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!document)
		{
			status = "Effect unavailable: " + CEffectCatalog::Get_Status();
			return false;
		}

		for (const auto& element : document->Elements)
		{
			const auto& timing = element.Detail.Timing;
			span =
				(std::max)(span,
						   1000.0 * (timing.fStartDelaySeconds + timing.fLifeTimeSeconds + timing.fAfterImageSeconds));
		}

		for (const auto& cue : document->ModelCues)
		{
			span = (std::max)(span, 1000.0 * (cue.fStartDelaySeconds + cue.fDurationSeconds));
		}
	}
	else
	{
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot;

		if (!CEffectV2Catalog::Get().Load_ResourceSnapshot(kind, resourceId, snapshot, status))
		{
			status = "Effect Append failed: " + status;
			return false;
		}

		// Match the existing V2 authoring preview span, including particles/trails
		// remaining after emission ends. The row does not stretch leaf envelopes.
		const auto leafSpan = [](const EFFECT_V2_DOCUMENT& document, const uint32_t explicitMs, const bool tailEnabled)
		{
			const auto& params = document.Desc.Params;
			const double rate = (std::max)(.001, static_cast<double>(params.fPlayRate));
			const double emission = explicitMs               ? explicitMs
									: params.fLifetime > 0.f ? std::ceil(params.fLifetime * 1000.0 / rate)
															 : 3000.0;
			const double tail = !tailEnabled ? 0.0
								: document.eType == EFFECT_V2_TYPE::PARTICLE
									? params.Particle.vLifetime.y * 1000.0 / rate
								: document.eType == EFFECT_V2_TYPE::TRAIL ? params.Trail.fPointLifetime * 1000.0 / rate
																		  : 0.0;

			return emission + std::ceil(tail);
		};

		if (kind == EFFECT_V2_RESOURCE_KIND::GROUP)
		{
			const auto* group = snapshot->Find_Group(resourceId);

			if (!group)
			{
				status = "Selected Effect group is unavailable.";
				return false;
			}

			span = group->iDurationMs;

			if (!group->iDurationMs)
			{
				for (const auto& child : group->Children)
				{
					const auto* leaf = snapshot->Find_Document(child.strEffectId);

					if (!leaf)
					{
						status = "Selected Effect group child is unavailable.";
						return false;
					}

					span = (std::max)(span,
									  child.iStartMs + leafSpan(
														   *leaf,
														   child.iDurationMs,
														   child.eStop == EFFECT_V2_CHILD_STOP::DEACTIVATE));
				}
			}
		}
		else
		{
			const auto* leaf = snapshot->Find_Document(resourceId);

			if (!leaf)
			{
				status = "Selected Effect leaf is unavailable.";
				return false;
			}

			span = leafSpan(*leaf, 0u, true);
		}
	}

	// 판단 2. span가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(span))
	{
		status = "Selected Effect has an invalid duration.";
		return false;
	}

	if (span > CWorldSequenceDocument::MAX_DURATION_MS)
	{
		status = "The natural effect duration exceeds the 600-second Motion limit.";
		return false;
	}

	durationMs = static_cast<uint32_t>((std::clamp)(std::ceil(span), 1., 600000.));

	return true;
}

NS_END

using namespace Client::WorldObjectToolEditing;

NS_BEGIN(Client)
// true 값을 m_Open에 기록한다.
void CWorldObjectTool::Open()
{
	m_Open = true;
	m_ResourcesOpen = m_SequencerOpen = m_DetailOpen = true;

	if (!m_Ready)
	{
		Load_Source();
	}
}

// 직접 호출 · CDevTool_Manager::Update_SequencerPreviewRoute(SequencerPreviewRequests.cpp)
// focusAnimationClips 값을 m_FocusAnimationClips에 기록한다. 입력 objectId를 Select_Object에 전달한다.
bool CWorldObjectTool::Open_ObjectMotion(
	const string& objectId,
	const string& instanceId,
	string& status,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& previewPlacement,
	const string& patternId,
	const string& occurrenceId,
	const bool sequenceWorkspace,
	const bool explicitPlacement,
	const bool focusAnimationClips)
{
	if (m_CompositionPlacementDirty)
	{
		status = m_Status =
			"Save the edited World box position before opening another Object. Current edits preserved.";
		return false;
	}

	// 판단 1. Open 호출은 Load_Source 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_Ready && !Load_Source())
	{
		status = m_Status;
		return false;
	}

	Finish_HistoryGesture(true);

	const auto* resource = m_Document.Find_ObjectResource(objectId);

	// 판단 2. Open 호출에 필요한 resource의 조건을 먼저 확인한다. !resource인 경우에는 false를 반환한다.
	if (!resource)
	{
		status = m_Status =
			"The selected Object is absent from the current Object Tool draft. Existing edits are preserved.";
		return false;
	}

	if (!instanceId.empty())
	{
		const auto states = StateIds(*resource);

		if (std::find(states.begin(), states.end(), instanceId) == states.end())
		{
			status = m_Status =
				"The selected Motion does not belong to this Object in the current draft. Existing edits are preserved.";
			return false;
		}
	}

	Open();
	Select_Object(objectId);

	if (!instanceId.empty())
	{
		Select_State(instanceId);
	}

	m_FocusAnimationClips = focusAnimationClips;

	if (focusAnimationClips)
	{
		m_DetailOpen = true;
		m_SelectedBoxKind = BOX_KIND::ANIMATION;
		m_SelectedAnimationRow = 0;
	}

	m_CompositionPreviewPlacement = previewPlacement;
	m_CompositionSavedPlacement = m_CompositionEditedPlacement = previewPlacement;
	m_CompositionPatternId = patternId;
	m_CompositionOccurrenceId = occurrenceId;
	m_CompositionSequenceWorkspace = sequenceWorkspace;
	m_CompositionExplicitPlacement = explicitPlacement;
	m_CompositionPreviewObjectId = previewPlacement ? objectId : string{};
	Remember_HistoryPlacementBaseline();

	if (previewPlacement)
	{
		m_PreviewAtCharacter = false;
	}

	status = m_Status =
		instanceId.empty()
			? "Opened Object settings. Save keeps edits."
			: "Opened the selected Motion. Emissions, movement and rotation are shared by every box using this Motion.";

	return true;
}

// m_TimelineDrag에 보관한 참조를 해제한다.
void CWorldObjectTool::Deactivate()
{
	Finish_HistoryGesture(true);
	m_TimelineDrag.reset();
	Stop_Preview();
	m_CompositionPreviewPlacement.reset();
	m_CompositionPreviewObjectId.clear();
}

// false 값을 m_InteractionRequested에 기록한다.
bool CWorldObjectTool::Consume_InteractionRequest()
{
	const bool requested = m_InteractionRequested;

	m_InteractionRequested = false;

	return requested;
}

bool CWorldObjectTool::Consume_ServerStopRequest()
{
	const bool requested = m_ServerStopRequested;

	m_ServerStopRequested = false;

	return requested;
}

void CWorldObjectTool::Set_ServerPlayPreparationPending(bool pending)
{
	m_ServerPreparationPending = pending;
}

void CWorldObjectTool::Set_ServerPlayStatus(string status)
{
	m_ServerPlayStatus = std::move(status);
}

void CWorldObjectTool::Set_AuthoringCommands(ISequencerAuthoringCommands& commands)
{
	m_pAuthoring = &commands;
}

// 호출 위치 · CWorldObjectTool::Render_SaveButton
// stagedBytes의 내용을 m_SourceBytes로 이동해 보관한다. CommitAuthoringWrites에 writes, preserveRecovery, m_Status를 인자로 전달한다.
bool CWorldObjectTool::Save_Source(const bool publishRuntime)
{
	Finish_HistoryGesture(true);

	if (!m_Ready || m_PublishProcess || !Matches_SourceBaseline())
	{
		return false;
	}

	auto stagedPath = m_SourcePath;
	const auto suffix = L".world-object-" + std::to_wstring(GetCurrentProcessId());
	stagedPath += suffix + L".stage";

	if (!m_Document.Save(stagedPath, m_MapTargets, m_DeployTargets, m_Status))
	{
		return false;
	}

	CWorldSequenceDocument verified;
	string stagedBytes;
	vector<LinkedAuthoringWrite> writes;
	const auto cleanup = [&]()
	{
		error_code ignored;
		std::filesystem::remove(stagedPath, ignored);

		for (const auto& write : writes)
		{
			std::filesystem::remove(write.stagedPath, ignored);
			std::filesystem::remove(write.rollbackPath, ignored);
		}
	};

	if (!verified.Load(stagedPath, AREA_ID, m_MapTargets, m_DeployTargets, m_Status) ||
		!m_Document.Is_Equivalent(verified) || !ReadSource(stagedPath, stagedBytes, m_Status) ||
		!Matches_SourceBaseline())
	{
		cleanup();
		return false;
	}

	bool linked = false, publishPatterns = false;
	const array<std::filesystem::path, 2> paths{
		CKoukuSaydonCompositionDocument::Resolve_Path(),
		CKoukuSaydonCompositionDocument::Resolve_SequencePath()};

	for (size_t index = 0; index < paths.size(); ++index)
	{
		error_code error;

		// 분할 폴더에 Active.json이 빠졌다면 저장본 손상이다. 선택 문서 자체가 없는 구형 경로만 건너뛴다.
		const auto sourceTarget = CKoukuSaydonCompositionDocument::Source_Target(paths[index]);

		if (sourceTarget == paths[index] && !std::filesystem::exists(sourceTarget, error) && !error)
		{
			if (m_CompositionPlacementDirty && index == (m_CompositionSequenceWorkspace ? 1u : 0u))
			{
				m_Status = "Edited World box source was removed. Current draft preserved.";
				cleanup();
				return false;
			}

			continue;
		}

		LinkedAuthoringWrite write;
		write.path = sourceTarget;

		if (!ReadSource(write.path, write.before, m_Status))
		{
			cleanup();
			return false;
		}

		CKoukuSaydonCompositionDocument owner(paths[index]);

		if (!owner.Reload(m_Status))
		{
			cleanup();
			return false;
		}

		auto candidate = owner.Get_LastGood();
		bool references = false;

		if (m_CompositionPlacementDirty && index == (m_CompositionSequenceWorkspace ? 1u : 0u))
		{
			auto pattern = std::find_if(
				candidate.Patterns.begin(),
				candidate.Patterns.end(),
				[&](const auto& row)
				{
					return row.strPatternId == m_CompositionPatternId;
				});

			// 판단 1. candidate.Patterns의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (pattern == candidate.Patterns.end() || !pattern->strLoadError.empty() || !m_CompositionSavedPlacement ||
				!m_CompositionEditedPlacement)
			{
				m_Status = "Edited World box owner is unavailable. Current sources and draft preserved.";
				cleanup();
				return false;
			}

			auto box = std::find_if(
				pattern->WorldOccurrences.begin(),
				pattern->WorldOccurrences.end(),
				[&](const auto& row)
				{
					return row.strOccurrenceId == m_CompositionOccurrenceId;
				});

			// 판단 2. pattern->WorldOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 cleanup을 호출한다.
			if (box == pattern->WorldOccurrences.end())
			{
				m_Status = "Edited World box was removed. Current sources and draft preserved.";
				cleanup();
				return false;
			}

			const auto& before = m_CompositionSavedPlacement->position;
			const auto& desired = m_CompositionEditedPlacement->position;
			auto placement = box->Placement.value_or(KOUKU_SAYDON_WORLD_PLACEMENT{});

			if (!box->Placement && m_CompositionExplicitPlacement)
			{
				m_Status = "Edited World box placement was removed on disk. Current sources and draft preserved.";
				cleanup();
				return false;
			}

			if (!box->Placement)
			{
				const auto& saved = *m_CompositionSavedPlacement;
				placement.Position = {saved.position.x, saved.position.y, saved.position.z};
				placement.RotationDegrees = {saved.rotationDegrees.x, saved.rotationDegrees.y, saved.rotationDegrees.z};
				placement.Scale = {saved.scale.x, saved.scale.y, saved.scale.z};
			}

			const array<float, 3> old{before.x, before.y, before.z}, next{desired.x, desired.y, desired.z};

			for (size_t axis = 0; axis < 3u; ++axis)
			{
				if (old[axis] == next[axis])
				{
					continue;
				}

				if (static_cast<float>(placement.Position[axis]) != old[axis] &&
					static_cast<float>(placement.Position[axis]) != next[axis])
				{
					m_Status = "World box position changed on disk. Current sources and draft preserved.";
					cleanup();
					return false;
				}

				placement.Position[axis] = next[axis];
			}

			box->Placement = placement;
			references = true;
		}

		if (!SynchronizeEmissionReferences(
				candidate,
				m_SavedDocument,
				verified,
				m_EmissionOrigins,
				m_EditedMotionIds,
				references,
				m_Status))
		{
			cleanup();
			return false;
		}

		linked = linked || references;
		publishPatterns = publishPatterns || (index == 0 && references);

		if (candidate == owner.Get_LastGood())
		{
			continue;
		}

		if (candidate.iRevision == UINT32_MAX)
		{
			m_Status = "Linked Composition revision is exhausted; all sources preserved.";
			cleanup();
			return false;
		}

		++candidate.iRevision;

		if (!CKoukuSaydonCompositionDocument::Validate(candidate, owner.Get_References(), m_Status))
		{
			cleanup();
			return false;
		}

		write.after = CKoukuSaydonCompositionDocument::Serialize(candidate);
		KOUKU_SAYDON_COMPOSITION_DOCUMENT reopened;

		if (!CKoukuSaydonCompositionDocument::Parse_Text(write.after, reopened, m_Status) ||
			!CKoukuSaydonCompositionDocument::Validate(reopened, owner.Get_References(), m_Status) ||
			CKoukuSaydonCompositionDocument::Serialize(reopened) != write.after)
		{
			cleanup();
			return false;
		}

		// 기존 다중 저장은 분리본 전체 대신 검증된 세대의 활성 포인터를 교체하고 실패 시 원래 포인터로 돌린다.
		string payload;

		if (!owner.Stage_LinkedSave(write.after, write.before, payload, m_Status) ||
			CKoukuSaydonCompositionDocument::Source_Target(paths[index]) != write.path)
		{
			cleanup();
			return false;
		}

		write.after = std::move(payload);
		write.stagedPath = write.path;
		write.stagedPath += suffix + L".stage";
		write.rollbackPath = write.path;
		write.rollbackPath += suffix + L".rollback";
		writes.push_back(std::move(write));
	}

	if (linked && (!m_pAuthoring || !m_pAuthoring->Check_LinkedCompositionSave(m_Status)))
	{
		if (m_Status.empty())
		{
			m_Status = "Linked Composition editor is unavailable. Sources preserved.";
		}

		cleanup();
		return false;
	}

	LinkedAuthoringWrite worldWrite;
	worldWrite.path = m_SourcePath;
	worldWrite.before = m_SourceBytes;
	worldWrite.after = stagedBytes;
	worldWrite.stagedPath = stagedPath;
	worldWrite.rollbackPath = m_SourcePath;
	worldWrite.rollbackPath += suffix + L".rollback";
	writes.push_back(std::move(worldWrite));

	for (const auto& write : writes)
	{
		if (!WriteAuthoringStage(write.stagedPath, write.after, m_Status) ||
			!WriteAuthoringStage(write.rollbackPath, write.before, m_Status))
		{
			cleanup();
			return false;
		}
	}

	bool preserveRecovery = false;

	if (!Matches_SourceBaseline() || !CommitAuthoringWrites(writes, preserveRecovery, m_Status))
	{
		if (!preserveRecovery)
		{
			cleanup();
		}

		return false;
	}

	cleanup();
	Remember_HistorySave();
	m_SourceBytes = std::move(stagedBytes);
	m_Document = std::move(verified);
	m_ResourceTreeView.valid = false;
	m_SavedDocument = m_Document;
	m_Dirty = false;
	++m_SavedGeneration;

	if (m_CompositionPlacementDirty)
	{
		m_CompositionExplicitPlacement = true;
	}

	m_CompositionSavedPlacement = m_CompositionEditedPlacement;
	m_CompositionPlacementDirty = false;
	Remember_HistoryPlacementBaseline();
	m_EmissionOrigins.clear();
	m_EditedMotionIds.clear();

	if (m_HistoryFrameDepth)
	{
		m_History.Begin(Capture_HistoryState());
	}

	m_PristinePatternId.clear();
	m_LinkedSavePending = m_LinkedSavePending || linked;
	m_PublishLinkedPatterns = m_PublishLinkedPatterns || publishPatterns;

	if (!publishRuntime)
	{
		/* Source-only: the authoring documents are on disk and the runtime
           keeps whatever the last explicit publish produced. */
		m_RuntimePublishStatus = "Publish pending for the saved Data.";
		m_Status =
			"Saved Object authoring sources to Data. Use Publish for WorldSequences and any linked Pattern updates.";
		return true;
	}

	m_Status = "Saved Object and linked Collider/Logic rows; applying World Object runtime data.";
	Start_Publish();

	return true;
}

bool CWorldObjectTool::Publish_Source()
{
	// 판단 1. 원본이 열려 있고 기존 게시가 끝났는지 검사한 뒤 월드 오브젝트 게시 프로세스를 시작한다.
	if (!m_Ready || m_PublishProcess)
	{
		m_Status = "Open an Object source and wait for the current Publish to finish.";
		return false;
	}

	if (m_Dirty)
	{
		m_Status = "Save Object changes to Data before Publish. Draft preserved.";
		return false;
	}

	if (!Matches_SourceBaseline() || !Refresh_LinkedPublication())
	{
		return false;
	}

	Start_Publish();

	if (!m_PublishProcess)
	{
		m_RuntimePublishStatus = m_Status;
	}

	return m_PublishProcess != nullptr;
}

// 호출 위치 · CWorldObjectTool::Commit_TimelineDrag
// instance->bindings에서 slotId 값이 slotId와 일치하는 항목을 찾는다.
bool CWorldObjectTool::Edit_AnimationTimeline(
	const string& instanceId,
	const string& slotId,
	const string& clipName,
	const uint32_t expectedStartMs,
	const uint32_t startMs,
	const uint32_t sourceInMs,
	const uint32_t sourceOutMs,
	string& status)
{
	const auto refuse = [&](const string& reason)
	{
		status = m_Status = reason + " Existing draft preserved.";
		return false;
	};

	if (!m_Ready && !Load_Source())
	{
		status = m_Status;
		return false;
	}

	HISTORY_SCOPE history(*this);

	if (m_PublishProcess)
	{
		return refuse("Wait for the current World publish to finish.");
	}

	const auto* instance = m_Document.Find_Instance(instanceId);
	auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	// 판단 1. sequence의 멤버 animationTracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!sequence)
	{
		return refuse("The selected World motion is no longer available.");
	}

	size_t index = sequence->animationTracks.size();

	for (size_t i = 0; i < sequence->animationTracks.size(); ++i)
	{
		const auto& row = sequence->animationTracks[i];

		// 판단 2. 이번 순회가 찾는 슬롯 ID는 slotId다. row.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (row.slotId != slotId || row.clipName != clipName || row.startMs != expectedStartMs)
		{
			continue;
		}

		if (index != sequence->animationTracks.size())
		{
			return refuse("The selected animation identity is ambiguous.");
		}

		index = i;
	}

	if (index == sequence->animationTracks.size())
	{
		return refuse("The selected animation changed. Select its current timeline box.");
	}

	const auto& current = sequence->animationTracks[index];

	if (current.loop || !std::isfinite(current.playbackRate) || current.playbackRate <= 0.f)
	{
		return refuse("Timeline trimming requires a finite animation with Range Loop off.");
	}

	const auto binding = std::find_if(
		instance->bindings.begin(),
		instance->bindings.end(),
		[&](const auto& row)
		{
			return row.slotId == slotId;
		});
	const auto* resource =
		binding != instance->bindings.end() && binding->targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE
			? m_Document.Find_ObjectResource(binding->targetId)
			: nullptr;

	if (!resource || !resource->sequenceInstanceId.empty() || resource->modelAssetId.empty())
	{
		return refuse("The animation needs its bound Object's native model catalog.");
	}

	const auto path = CRuntimeAssetRoot::Resolve(resource->modelAssetId);
	vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> catalog;
	string catalogStatus;

	if (path.empty() || !Engine::CWModelDecoder::Read_AnimationCatalog(path, catalog, catalogStatus))
	{
		return refuse("Animation catalog unavailable: " + resource->modelAssetId + ": " + catalogStatus);
	}

	const auto durationOf = [&](const string& name)
	{
		const auto found = std::find_if(
			catalog.begin(),
			catalog.end(),
			[&](const auto& row)
			{
				return row.name == name;
			});

		return found == catalog.end() ? 0.
									  : double(found->durationTicks) / Engine::CAnimation::COOKED_TICK_RATE * 1000.;
	};
	const double nativeMs = durationOf(clipName);

	if (!std::isfinite(nativeMs) || nativeMs <= 0. || sourceInMs >= sourceOutMs || double(sourceInMs) >= nativeMs ||
		double(sourceOutMs) > nativeMs + 1.)
	{
		return refuse("Source In/Out must describe a nonempty range inside the native clip.");
	}

	const WORLD_SEQUENCE_ANIMATION_TRACK* previous = nullptr;
	uint32_t nextStart = sequence->durationMs;

	for (size_t i = 0; i < sequence->animationTracks.size(); ++i)
	{
		const auto& row = sequence->animationTracks[i];

		if (i == index || row.slotId != slotId)
		{
			continue;
		}

		if (row.startMs < expectedStartMs && (!previous || row.startMs > previous->startMs))
		{
			previous = &row;
		}

		if (row.startMs > expectedStartMs)
		{
			nextStart = (std::min)(nextStart, row.startMs);
		}
	}

	const auto clipLabel = [](const WORLD_SEQUENCE_ANIMATION_TRACK& row)
	{
		return row.displayName.empty() ? row.clipName : row.displayName + " [" + row.clipName + "]";
	};
	const auto localTime = [](const double value)
	{
		char text[64]{};
		std::snprintf(text, sizeof(text), "%.3f ms", value);
		return string(text);
	};
	double previousEnd = 0.;

	if (previous)
	{
		previousEnd = expectedStartMs;

		if (!previous->loop)
		{
			const double duration = durationOf(previous->clipName);
			const double end = previous->sourceEndMs ? (std::min)(double(previous->sourceEndMs), duration) : duration;

			if (!std::isfinite(duration) || duration <= 0. || !std::isfinite(previous->playbackRate) ||
				previous->playbackRate <= 0.f || end <= previous->sourceStartMs)
			{
				return refuse("The preceding animation has no valid native range.");
			}

			previousEnd =
				(std::min)(previousEnd, previous->startMs + (end - previous->sourceStartMs) / previous->playbackRate);
		}

		if (startMs <= previous->startMs)
		{
			return refuse(
				"Animation '" + clipLabel(current) + "' must stay after preceding clip '" + clipLabel(*previous) +
				"'. Start must be greater than " + localTime(previous->startMs) + " (Motion local time).");
		}
	}

	const double endMs = double(startMs) + double(sourceOutMs - sourceInMs) / current.playbackRate;

	if (double(startMs) + .001 < previousEnd || startMs >= nextStart || !std::isfinite(endMs) ||
		endMs > double(nextStart) + .001)
	{
		if (double(startMs) + .001 < previousEnd)
		{
			return refuse(
				"Animation '" + clipLabel(current) + "' overlaps preceding clip '" + clipLabel(*previous) +
				"'. Earliest start is " + localTime(previousEnd) + " (Motion local time).");
		}

		if (!std::isfinite(endMs))
		{
			return refuse("Animation '" + clipLabel(current) + "' has a non-finite end time (Motion local time).");
		}

		const auto next = std::find_if(
			sequence->animationTracks.begin(),
			sequence->animationTracks.end(),
			[&](const auto& row)
			{
				return row.slotId == slotId && row.startMs == nextStart;
			});

		if (next != sequence->animationTracks.end())
		{
			return refuse(
				"Animation '" + clipLabel(current) + "' overlaps following clip '" + clipLabel(*next) +
				"'. Start must be before " + localTime(nextStart) + "; end must not exceed it (Motion local time).");
		}

		return refuse(
			"Animation '" + clipLabel(current) + "' exceeds World motion '" + sequence->displayName + "' [" +
			sequence->sequenceId + "]. Start must be before " + localTime(nextStart) +
			"; end must not exceed it (Motion local time).");
	}

	if (current.startMs == startMs && current.sourceStartMs == sourceInMs && current.sourceEndMs == sourceOutMs)
	{
		status = "Animation timing is unchanged.";
		return true;
	}

	auto candidate = m_Document;
	auto* staged = candidate.Find_Template(sequence->sequenceId);
	auto& edited = staged->animationTracks[index];
	edited.startMs = startMs;
	edited.sourceStartMs = sourceInMs;
	edited.sourceEndMs = sourceOutMs;
	string validation;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, validation))
	{
		return refuse("Animation edit refused: " + validation + ".");
	}

	// Keep outstanding template references and every other draft field intact.
	const string templateId = sequence->sequenceId;
	*sequence = std::move(*staged);
	m_EditedMotionIds.insert(templateId);
	Mark_Dirty();
	status = m_Status = "Animation timing updated. Save commits the World draft.";

	return true;
}

// 호출 위치 · CWorldObjectTool::Restore_TimelineHistory
// 필요하면 원본을 로드하고 현재 문서 리비전에 맞는 읽기 전용 이력 사본을 반환한다.
shared_ptr<const CWorldSequenceDocument> CWorldObjectTool::Capture_TimelineHistory(const bool prepare)
{
	// 판단 1. 같은 리비전은 사본을 재사용하고 준비 실패는 nullptr다.
	if (prepare && !m_Ready && !Load_Source())
	{
		return nullptr;
	}

	if (!m_Ready)
	{
		return nullptr;
	}

	if (!m_HistoryDocument || m_HistoryDocument->Get_Revision() != m_Document.Get_Revision())
	{
		m_HistoryDocument = std::make_shared<const CWorldSequenceDocument>(m_Document);
	}

	return m_HistoryDocument;
}

// Apply_HistoryState에 state를 인자로 전달한다.
bool CWorldObjectTool::Restore_TimelineHistory(
	const shared_ptr<const CWorldSequenceDocument>& expected,
	const shared_ptr<const CWorldSequenceDocument>& desired,
	string& status)
{
	if (!m_Ready || m_PublishProcess || !expected || !desired)
	{
		status = m_Status = "World animation owner is unavailable or publishing. History was preserved.";
		return false;
	}

	const auto current = Capture_TimelineHistory();

	if (current != expected)
	{
		auto observed = m_Document;
		auto baseline = *expected;
		const auto revision = (std::max)(observed.Get_Revision(), baseline.Get_Revision());

		while (observed.Get_Revision() < revision)
		{
			observed.Touch();
		}

		while (baseline.Get_Revision() < revision)
		{
			baseline.Touch();
		}

		if (!observed.Is_Equivalent(baseline))
		{
			status = m_Status = "Object draft changed after this timeline edit. Both histories were preserved.";
			return false;
		}
	}

	Finish_HistoryGesture(true);

	auto state = Capture_HistoryState();

	m_History.Begin(state);
	state.document = desired;

	// 판단 1. m_Status 갱신은 Apply_HistoryState 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Apply_HistoryState(state))
	{
		m_History.Cancel();
		status = m_Status;
		return false;
	}

	// The Object owner records an external replay too, so its own controls
	// remain a chronological history of the draft currently on screen.
	Finish_HistoryGesture(true);
	status = m_Status = "World animation timeline restored. Save commits the current draft.";

	return true;
}

// 반환할 state의 document에 m_HistoryDocument를 기록한다. object에는 m_SelectedObject를 대응시킨다.
CWorldObjectTool::HISTORY_STATE CWorldObjectTool::Capture_HistoryState()
{
	if (!m_HistoryDocument || m_HistoryDocument->Get_Revision() != m_Document.Get_Revision())
	{
		m_HistoryDocument = std::make_shared<const CWorldSequenceDocument>(m_Document);
	}

	HISTORY_STATE state;
	state.document = m_HistoryDocument;
	state.object = m_SelectedObject;
	state.group = m_SelectedGroup;
	state.instance = m_SelectedInstance;
	state.folder = m_SelectedFolder;
	state.resources = m_SelectedResources;
	state.resourceAnchor = m_ResourceAnchorKind;
	state.selectionAnchor = m_ResourceSelectionAnchor;
	state.track = m_SelectedTrack;
	state.animation = m_SelectedAnimationRow;
	state.effect = m_SelectedEffectRow;
	state.collider = m_SelectedColliderRow;
	state.key = m_SelectedKey;
	state.boxKind = m_SelectedBoxKind;
	state.clockMs = m_ClockMs;
	state.editedMotions = m_EditedMotionIds;
	state.previewObject = m_CompositionPreviewObjectId;
	state.pattern = m_CompositionPatternId;
	state.occurrence = m_CompositionOccurrenceId;
	state.sequenceWorkspace = m_CompositionSequenceWorkspace;
	state.previewPlacement = m_CompositionPreviewPlacement;
	state.editedPlacement = m_CompositionEditedPlacement;
	state.previewAtCharacter = m_PreviewAtCharacter;
	state.savedGeneration = m_SavedGeneration;
	state.emissionOrigins = m_EmissionOrigins;

	return state;
}

// 가장 바깥쪽 이력 프레임에서 도구가 준비됐고 대기 중 변경이 없을 때 현재 월드 상태를 한 번 캡처한다.
void CWorldObjectTool::Begin_HistoryFrame()
{
	if (m_HistoryFrameDepth++ == 0u && m_Ready && !m_History.Is_Pending())
	{
		m_History.Begin(Capture_HistoryState());
	}
}

void CWorldObjectTool::End_HistoryFrame()
{
	// 판단 1. m_HistoryRequest의 기존 값을 꺼내고 같은 자리에 0를 남겨 이미 처리한 상태가 다시 소비되지 않게 한다.
	if (!m_HistoryFrameDepth || --m_HistoryFrameDepth)
	{
		return;
	}

	Finish_HistoryGesture();

	const int request = std::exchange(m_HistoryRequest, 0);

	if (!request || m_PublishProcess)
	{
		return;
	}

	const auto apply = [this](const HISTORY_STATE& state)
	{
		return Apply_HistoryState(state);
	};
	const bool applied = request < 0 ? m_History.Undo(apply) : m_History.Redo(apply);

	if (applied)
	{
		m_Status = request < 0 ? "Object edit undone. Save commits this draft; published data is unchanged."
							   : "Object edit redone. Save commits this draft; published data is unchanged.";
	}
}

// 호출 위치 · CWorldObjectTool::Restore_TimelineHistory
// 편집 이력이 대기 중일 때 문서와 배치 수정 상태를 캡처해 커밋한다.
void CWorldObjectTool::Finish_HistoryGesture(const bool force)
{
	// 판단 1. 강제 종료가 아니면 드래그·아이템 조작·단계 길이 조정이 끝날 때까지 기다린다.
	if (!m_Ready || !m_History.Is_Pending())
	{
		return;
	}

	if (!force && ImGui::GetCurrentContext() &&
		(ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left) || m_TimelineDrag ||
		 !m_StageResizeSequence.empty()))
	{
		return;
	}

	m_History.Commit(
		Capture_HistoryState(),
		[](const HISTORY_STATE& before, const HISTORY_STATE& after)
		{
			// Selection, playback and preview placement alone are not document edits.
			return before.document == after.document && before.editedPlacement == after.editedPlacement;
		});
}

// revision 값이 UINT32_MAX와 같은 경우 false를 반환한다. staged의 내용을 m_Document로 이동해 보관한다. state.object 값을 m_SelectedObject에 대응시켜 기록한다.
bool CWorldObjectTool::Apply_HistoryState(const HISTORY_STATE& state)
{
	if (!m_Ready || m_PublishProcess || !state.document)
	{
		m_Status = "Wait for Object publication before Undo / Redo. Current draft preserved.";
		return false;
	}

	auto staged = *state.document;

	// The editor permits unfinished model-less resources. History restores that
	// same authoring state; full runtime validation remains owned by Save/Play.
	if (!staged.Validate_ObjectHierarchy(m_Status))
	{
		return false;
	}

	const auto revision =
		(std::max)({staged.Get_Revision(), m_Document.Get_Revision(), m_SavedDocument.Get_Revision()});

	if (revision == UINT32_MAX)
	{
		m_Status = "Object revision is exhausted. Current draft and history preserved.";
		return false;
	}

	// A restored value still receives a fresh revision for timeline/preview consumers.
	while (staged.Get_Revision() <= revision)
	{
		staged.Touch();
	}

	auto saved = m_SavedDocument;

	while (saved.Get_Revision() < staged.Get_Revision())
	{
		saved.Touch();
	}

	const bool documentDirty = !staged.Is_Equivalent(saved);
	auto origins = state.emissionOrigins;

	// 판단 1. entry->second에 넣을 값은 staged.Get_Templates()의 각 항목에서 가져온다.
	for (const auto& sequence : staged.Get_Templates())
	{
		auto [entry, inserted] = origins.try_emplace(sequence.sequenceId);

		if (inserted)
		{
			for (uint32_t i = 0u; i < sequence.objectMotion.EmissionCount(); ++i)
			{
				entry->second.push_back(i);
			}
		}

		// Old saved ordinals must never be reused against a newer linked baseline.
		// A removed origin stays invalid, so existing Save validation preserves
		// linked Collider/Logic rows instead of attaching a restored row to a stranger.
		for (const auto& transition : m_HistorySaves)
		{
			if (transition.generation >= state.savedGeneration)
			{
				if (const auto changed = transition.origins.find(sequence.sequenceId);
					changed != transition.origins.end())
				{
					for (auto& origin : entry->second)
					{
						if (origin == UINT32_MAX)
						{
							continue;
						}

						const auto found = std::find(changed->second.begin(), changed->second.end(), origin);
						origin = found == changed->second.end()
									 ? UINT32_MAX
									 : static_cast<uint32_t>(found - changed->second.begin());
					}
				}
			}
		}
	}

	const auto key = History_PlacementKey(state.pattern, state.occurrence, state.sequenceWorkspace);
	const auto placementBaseline = m_HistoryPlacementBaselines.find(key);

	if (state.editedPlacement && !state.occurrence.empty() && placementBaseline == m_HistoryPlacementBaselines.end())
	{
		m_Status = "The World box save baseline is unavailable. Current draft and history preserved.";
		return false;
	}

	auto snapshot = std::make_shared<const CWorldSequenceDocument>(staged);

	// Restoration stops the existing preview; it never starts a fallible new runtime.
	Stop_Preview();
	m_PendingEffectPreviewDocument.reset();
	m_PreviewPreparationPending = false;
	m_PlayAfterPreparation = false;
	m_TimelineDrag.reset();
	m_StageResizeSequence.clear();
	m_TravelDraft.reset();
	m_Document = std::move(staged);
	m_HistoryDocument = std::move(snapshot);
	m_ResourceTreeView.valid = false;
	m_SelectedObject = state.object;
	m_SelectedGroup = state.group;
	m_SelectedInstance = state.instance;
	m_SelectedFolder = state.folder;
	m_SelectedResources = state.resources;
	m_ResourceAnchorKind = state.resourceAnchor;
	m_ResourceSelectionAnchor = state.selectionAnchor;
	m_SelectedTrack = state.track;
	m_SelectedAnimationRow = state.animation;
	m_SelectedEffectRow = state.effect;
	m_SelectedColliderRow = state.collider;
	m_SelectedKey = state.key;
	m_SelectedBoxKind = state.boxKind;
	m_ClockMs = state.clockMs;
	m_PreviewAtCharacter = state.previewAtCharacter;
	m_CompositionPreviewObjectId = state.previewObject;
	m_CompositionPatternId = state.pattern;
	m_CompositionOccurrenceId = state.occurrence;
	m_CompositionSequenceWorkspace = state.sequenceWorkspace;
	m_CompositionPreviewPlacement = state.previewPlacement;
	m_CompositionEditedPlacement = state.editedPlacement;

	// 판단 2. placementBaseline가 m_HistoryPlacementBaselines의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (placementBaseline != m_HistoryPlacementBaselines.end())
	{
		m_CompositionSavedPlacement = placementBaseline->second.first;
		m_CompositionExplicitPlacement = placementBaseline->second.second;
	}
	else
	{
		m_CompositionSavedPlacement.reset();
		m_CompositionExplicitPlacement = false;
	}

	m_CompositionPlacementDirty = m_CompositionEditedPlacement != m_CompositionSavedPlacement;
	m_Dirty = documentDirty || m_CompositionPlacementDirty;
	m_EmissionOrigins = std::move(origins);
	m_EditedMotionIds = state.editedMotions;

	if (state.savedGeneration != m_SavedGeneration && documentDirty)
	{
		for (const auto& sequence : m_Document.Get_Templates())
		{
			m_EditedMotionIds.insert(sequence.sequenceId);
		}

		for (const auto& sequence : m_SavedDocument.Get_Templates())
		{
			m_EditedMotionIds.insert(sequence.sequenceId);
		}
	}

	m_AnimationObjectId.clear();
	m_AnimationCandidateObjectId.clear();
	m_AnimationCandidateModelAssetId.clear();
	m_TimelineAnimationCatalogs.clear();
	m_PristinePatternId.clear();

	if (const auto* instance = m_Document.Find_Instance(m_SelectedInstance))
	{
		if (const auto* sequence = m_Document.Find_Template(instance->templateId))
		{
			m_GroupCount = static_cast<int>(sequence->objectMotion.EmissionCount());
		}
	}

	Reveal_Resource(m_SelectedFolder.empty() ? m_SelectedObject : m_SelectedFolder);
	m_ResourcesOpen = m_SequencerOpen = m_DetailOpen = true;

	return true;
}

// “Redo” 조작을 받으면 m_HistoryRequest를 1로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CWorldObjectTool::Render_HistoryControls(const char* id)
{
	ImGui::PushID(id);

	const bool blocked = !m_Ready || m_PublishProcess || m_TimelineDrag.has_value() || !m_StageResizeSequence.empty();
	ImGui::BeginDisabled(blocked || !m_History.Count_Undo());

	// 판단 1. ‘Undo’에 선택 입력이 들어온 프레임에만 m_HistoryRequest에 -1 값을 저장한다.
	if (ImGui::Button("Undo"))
	{
		m_HistoryRequest = -1;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(blocked || !m_History.Count_Redo());

	if (ImGui::Button("Redo"))
	{
		m_HistoryRequest = 1;
	}

	ImGui::EndDisabled();

	const auto& io = ImGui::GetIO();

	if (!blocked && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyCtrl && !io.KeyAlt &&
		!io.WantTextInput && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
	{
		if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
		{
			m_HistoryRequest = io.KeyShift ? 1 : -1;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
		{
			m_HistoryRequest = 1;
		}
	}

	ImGui::PopID();
}

// 패턴과 발생 ID가 모두 있을 때 워크스페이스까지 포함한 키로 저장된 배치와 명시적 배치 상태를 기록해 이력 복원 기준을 남긴다.
void CWorldObjectTool::Remember_HistoryPlacementBaseline()
{
	if (!m_CompositionPatternId.empty() && !m_CompositionOccurrenceId.empty())
	{
		m_HistoryPlacementBaselines
			[History_PlacementKey(m_CompositionPatternId, m_CompositionOccurrenceId, m_CompositionSequenceWorkspace)] =
				{m_CompositionSavedPlacement, m_CompositionExplicitPlacement};
	}
}

void CWorldObjectTool::Remember_HistorySave()
{
	HISTORY_SAVE saved;
	saved.generation = m_SavedGeneration;

	for (const auto& [id, origins] : m_EmissionOrigins)
	{
		bool identity = true;
		const auto* before = m_SavedDocument.Find_Template(id);

		if (!before || origins.size() != before->objectMotion.EmissionCount())
		{
			identity = false;
		}

		for (size_t i = 0; i < origins.size(); ++i)
		{
			if (origins[i] != i)
			{
				identity = false;
			}
		}

		if (!identity)
		{
			saved.origins.emplace(id, origins);
		}
	}

	// 판단 1. saved 항목을 m_HistorySaves 끝에 추가해 수집한 순서를 보존한다.
	if (!saved.origins.empty())
	{
		m_HistorySaves.push_back(std::move(saved));
	}
}

// 호출 위치 · CWorldObjectTool::Remember_HistoryPlacementBaseline
// (sequence 조건을 만족하는 경우 "sequence:" : "action:") + std::to_string(pattern.size()) + "를 반환한다. 그 밖에는 " + pattern + occurrence를 반환한다.
string CWorldObjectTool::History_PlacementKey(const string& pattern, const string& occurrence, const bool sequence)
{
	return (sequence ? "sequence:" : "action:") + std::to_string(pattern.size()) + ":" + pattern + occurrence;
}

// staged의 내용을 m_Document로 이동해 보관한다. CProjectDataRoot가 관리하는 상태의 조회를 Resolve에 맡긴다.
bool CWorldObjectTool::Load_Source()
{
	const auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. 현재 활성 레벨과 KOUKUSAYDON_ARENA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		m_SourceLoadDeferred = !m_Ready;
		m_Status = "Enter KoukuSaydon to load Object Resources, or retry with Reload Source.";
		return false;
	}

	// A source/validation failure requires an explicit retry, never frame-by-frame I/O.
	m_SourceLoadDeferred = false;

	const auto directory = std::filesystem::path("Maps/Authoring") / AREA_ID;
	const auto sourcePath = CProjectDataRoot::Resolve(directory / (string(AREA_ID) + ".worldsequences.json"));
	const auto placementPath = CProjectDataRoot::Resolve(directory / (string(AREA_ID) + ".mapplacements"));
	const auto deployPath = CProjectDataRoot::Resolve(directory / (string(AREA_ID) + ".deployplacements"));
	string sourceBefore, mapBefore, deployBefore;

	// 판단 2. staged.Load도 sourcePath를 사용하므로 먼저 ReadSource의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ReadSource(sourcePath, sourceBefore, m_Status) || !ReadSource(placementPath, mapBefore, m_Status) ||
		!ReadSource(deployPath, deployBefore, m_Status, true))
	{
		return false;
	}

	WORLD_SEQUENCE_PLACEMENT_MAP map;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;
	level->Get_WorldObjectValidationTargets(map, deploy);
	CWorldSequenceDocument staged;

	if (!staged.Load(sourcePath, AREA_ID, map, deploy, m_Status))
	{
		return false;
	}

	string sourceAfter, mapAfter, deployAfter;

	if (!ReadSource(sourcePath, sourceAfter, m_Status) || !ReadSource(placementPath, mapAfter, m_Status) ||
		!ReadSource(deployPath, deployAfter, m_Status, true))
	{
		return false;
	}

	if (sourceBefore != sourceAfter || mapBefore != mapAfter || deployBefore != deployAfter)
	{
		m_Status = "Linked authoring source changed during Reload; existing draft preserved.";
		return false;
	}

	Stop_Preview();
	m_Document = std::move(staged);
	m_ResourceTreeView.valid = false;
	m_TimelineAnimationCatalogs.clear();
	m_TimelineDrag.reset();
	m_SavedDocument = m_Document;
	m_TravelDraft.reset();
	m_MapTargets = std::move(map);
	m_DeployTargets = std::move(deploy);
	m_SourcePath = sourcePath;
	m_PlacementPath = placementPath;
	m_DeployPath = deployPath;
	m_SourceBytes = std::move(sourceAfter);
	m_PlacementBytes = std::move(mapAfter);
	m_DeployBytes = std::move(deployAfter);
	m_Ready = true;
	m_Dirty = false;
	++m_SavedGeneration;
	m_EmissionOrigins.clear();
	m_EditedMotionIds.clear();
	m_PristinePatternId.clear();
	m_AnimationObjectId.clear();
	m_AnimationCandidateObjectId.clear();
	m_AnimationCandidateModelAssetId.clear();

	if (Preview_Group())
	{
		m_SelectedObject = m_SelectedGroup;
	}

	if (!m_Document.Find_ObjectResource(m_SelectedObject))
	{
		m_SelectedObject =
			m_Document.Get_ObjectResources().empty() ? "" : m_Document.Get_ObjectResources().front().objectId;
	}

	Select_Object(m_SelectedObject);
	m_RuntimePublishStatus = "Loaded Data; runtime publication status was not checked.";
	m_Status = "Source loaded. Save writes Object edits to Data; Publish applies the saved runtime files.";
	m_History.Clear();
	m_HistoryDocument.reset();
	m_HistorySaves.clear();
	m_HistoryPlacementBaselines.clear();
	m_HistoryRequest = 0;
	Remember_HistoryPlacementBaseline();

	return true;
}

// 저장·게시 버튼을 나란히 그리고 문서 준비 전이나 게시 중에 저장을 비활성화한다.
bool CWorldObjectTool::Render_SaveButton()
{
	// 판단 1. 저장을 클릭하면 로컬 원본을 저장하고 클릭 여부를 돌려준다.
	ImGui::PushID("LocalMotionSave");
	ImGui::BeginDisabled(!m_Ready || m_PublishProcess != nullptr);

	const bool clicked = ImGui::Button("Save");
	ImGui::EndDisabled();

	if (m_PublishProcess != nullptr)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("Publish in progress.");
	}

	ImGui::SameLine();
	Render_PublishButton();
	ImGui::PopID();

	if (clicked)
	{
		Save_Source(false);
	}

	// Save replaces m_Document: the caller must return before reading document references.
	return clicked;
}

// 화면의 “Publish” 항목의 입력 분기에서 Publish_Source를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_PublishButton()
{
	ImGui::BeginDisabled(!m_Ready || m_Dirty || m_PublishProcess != nullptr);

	// 판단 1. ‘Publish’에 선택 입력이 들어온 프레임에만 Publish_Source을 호출한다.
	if (ImGui::Button("Publish"))
	{
		(void)Publish_Source();
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			m_Dirty
				? "Save pending Object edits to Data first."
				: "Publish saved WorldSequences, then any linked Pattern updates through their existing publishers.");
	}

	ImGui::EndDisabled();
}

// 현재 월드 오브젝트 문서의 미저장 변경과 최근 저장·게시 상태를 편집 창에 표시한다.
void CWorldObjectTool::Render_SaveStatus() const
{
	ImGui::TextDisabled("%s", m_Dirty ? "Data: unsaved local changes" : "Data: saved");
	ImGui::TextWrapped("%s", m_RuntimePublishStatus.c_str());

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}
}

void CWorldObjectTool::Render_ColliderPreview()
{
	if (!m_PreviewActive || !m_PreviewLevel || m_ColliderPreviewFrame == ImGui::GetFrameCount())
	{
		return;
	}

	// 판단 1. m_PreviewLevel 값이 CLevel_KoukuSaydonArena::Get_Active()와 다른 경우 이 단계에서 반환한다. CLevel_KoukuSaydonArena가 관리하는 상태의 조회를 Get_Active에 맡긴다.
	if (m_PreviewLevel != CLevel_KoukuSaydonArena::Get_Active())
	{
		return;
	}

	m_ColliderPreviewFrame = ImGui::GetFrameCount();
	m_PreviewLevel->Debug_DrawWorldObjectColliderPreview();
}

// ReadSource에 m_SourcePath, source, m_Status를 인자로 전달한다.
bool CWorldObjectTool::Matches_SourceBaseline()
{
	string source, map, deploy;

	// 판단 1. CWorldObjectTool::Start_Publish에서 이 반환값을 받으면 m_Status 값을 갱신한다.
	if (!ReadSource(m_SourcePath, source, m_Status) || !ReadSource(m_PlacementPath, map, m_Status) ||
		!ReadSource(m_DeployPath, deploy, m_Status, true))
	{
		return false;
	}

	if (source != m_SourceBytes || map != m_PlacementBytes || deploy != m_DeployBytes)
	{
		m_Status = "Save conflict: linked source changed on disk. Draft preserved; Reload Source before saving.";
		return false;
	}

	return true;
}

// 저장된 모션·오브젝트 그룹을 참조하는 쿠크 합성 및 시퀀스 문서를 확인해 연동 저장과 패턴 게시가 필요한지 갱신한다.
bool CWorldObjectTool::Refresh_LinkedPublication()
{
	// Save-only publication requirements must survive a Client restart. Rebuild
	// the relationship from saved source IDs, not a new flag file or UI selection.
	bool linked = m_LinkedSavePending, publishPatterns = m_PublishLinkedPatterns;
	const auto hasMotion = [&](const string& id)
	{
		// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (id.empty())
		{
			return false;
		}

		if (m_SavedDocument.Find_Instance(id))
		{
			return true;
		}

		const auto* group = m_SavedDocument.Find_ObjectResource(id);

		return group && std::any_of(
							group->motionInstanceIds.begin(),
							group->motionInstanceIds.end(),
							[&](const auto& member)
							{
								return m_SavedDocument.Find_Instance(member) != nullptr;
							});
	};
	const array<std::filesystem::path, 2> paths{
		CKoukuSaydonCompositionDocument::Resolve_Path(),
		CKoukuSaydonCompositionDocument::Resolve_SequencePath()};

	for (size_t index = 0u; index < paths.size(); ++index)
	{
		error_code error;

		// 분할 폴더에 Active.json이 빠졌다면 저장본 손상이다. 선택 문서 자체가 없는 구형 경로만 건너뛴다.
		const auto sourceTarget = CKoukuSaydonCompositionDocument::Source_Target(paths[index]);

		if (sourceTarget == paths[index] && !std::filesystem::exists(sourceTarget, error) && !error)
		{
			continue;
		}

		if (error)
		{
			m_Status = "Cannot inspect linked Composition source: " + error.message();
			return false;
		}

		CKoukuSaydonCompositionDocument owner(paths[index]);

		if (!owner.Reload(m_Status))
		{
			return false;
		}

		const auto& source = owner.Get_LastGood();
		bool references = std::any_of(
			source.Worlds.begin(),
			source.Worlds.end(),
			[&](const auto& world)
			{
				return hasMotion(world.strSequenceInstanceId);
			});

		for (const auto& logic : source.Logics)
		{
			references = references || hasMotion(logic.Region.strWorldSequenceInstanceId) ||
						 hasMotion(logic.Attachment.strTargetWorldInstanceId) ||
						 hasMotion(logic.Attachment.strMotionInstanceId);

			for (const auto& contact : logic.Contact.ContactMotions)
			{
				references = references || hasMotion(contact.strMotionInstanceId);
			}
		}

		linked = linked || references;
		publishPatterns = publishPatterns || (index == 0u && references);
	}

	// 판단 2. m_pAuthoring의 멤버 Check_LinkedCompositionSave에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (linked && !m_pAuthoring)
	{
		m_Status = "Linked Composition editor is unavailable. Saved sources and drafts preserved.";
		return false;
	}

	if (linked && !m_pAuthoring->Check_LinkedCompositionSave(m_Status))
	{
		return false;
	}

	m_LinkedSavePending = linked;
	m_PublishLinkedPatterns = publishPatterns;

	return true;
}

// process.hProcess 값을 m_PublishProcess에 대응시켜 기록한다.
void CWorldObjectTool::Start_Publish()
{
	if (!m_Ready || m_Dirty || m_PublishProcess)
	{
		return;
	}

	if (!Matches_SourceBaseline())
	{
		m_Status = "Publish stopped because linked source changed. Reload Source before retrying.";
		return;
	}

	const auto root = CProjectDataRoot::Get().parent_path();

	const auto script = root / L"Tools/MapPipeline/Publish-MapAuthoring.ps1";

	// 판단 1. m_PublishLog 갱신에 필요한 filesystem의 조건을 먼저 확인한다. !std::filesystem::is_regular_file(script)인
	// 경우에는 이 호출을 끝낸다.
	if (!std::filesystem::is_regular_file(script))
	{
		m_Status = "Saved; apply failed: publisher is missing. Publish to retry.";
		return;
	}

	wchar_t temporary[MAX_PATH]{};

	if (!GetTempPathW(MAX_PATH, temporary))
	{
		m_Status = "Saved; apply failed: log folder is unavailable. Publish to retry.";
		return;
	}

	m_PublishLog =
		std::filesystem::path(temporary) / (L"LostArk-WorldObject-" + std::to_wstring(GetCurrentProcessId()) + L".log");
	Client::CToolProcessRunner runner;
	const auto logStatus = runner.Open_Log(m_PublishLog.c_str(), FILE_SHARE_READ, CREATE_ALWAYS);

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED)
	{
		m_Status = "Saved; apply failed: cannot create log. Publish to retry.";
		return;
	}

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::INPUT_FAILED)
	{
		m_Status = "Saved; apply failed: cannot prepare input. Publish to retry.";
		return;
	}

	wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script.wstring() +
					  L"\" -AreaId LV_LUT_MIDNIGHTC_ED -Scope WorldSequences -Mode Publish";
	const auto process = runner.Start(command, root.c_str());

	if (!process.hProcess)
	{
		m_Status = "Saved; apply failed: cannot start publisher. Publish to retry.";
		return;
	}

	m_PublishProcess = process.hProcess;
	m_RuntimePublishStatus = "WorldSequences Publish is running.";
	m_Status =
		"Publishing saved WorldSequences. Linked Pattern updates follow when required. Log: " + m_PublishLog.string();
}

// 월드 오브젝트 게시기가 끝났는지 확인해 종료 코드와 후속 연동 저장을 처리한다.
void CWorldObjectTool::Poll_Publish()
{
	// 판단 1. 쿠크 아레나가 활성 상태이면 게시한 런타임을 다시 로드한다.
	if (!m_PublishProcess || WaitForSingleObject(m_PublishProcess, 0) == WAIT_TIMEOUT)
	{
		return;
	}

	DWORD code = 1;

	GetExitCodeProcess(m_PublishProcess, &code);
	CloseHandle(m_PublishProcess);
	m_PublishProcess = nullptr;

	if (code != 0)
	{
		m_RuntimePublishStatus = "WorldSequences Publish failed; the previous runtime files were preserved.";
		m_Status = "Saved; apply failed (" + std::to_string(code) +
				   "). Previous runtime preserved. Publish to retry. Log: " + m_PublishLog.string();
		return;
	}

	++m_SavedGeneration;
	m_RuntimePublishStatus = "WorldSequences runtime files published.";
	string runtimeStatus;

	if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
	{
		if (!level->Reload_WorldObjectRuntime(runtimeStatus))
		{
			m_Status = "Saved and runtime files applied; next-play reload pending: " + runtimeStatus;
			return;
		}
	}

	if (m_LinkedSavePending)
	{
		string status;

		if (!m_pAuthoring || !m_pAuthoring->Reload_LinkedComposition(m_PublishLinkedPatterns, status))
		{
			m_Status =
				"Object sources and Map applied; linked Composition apply is pending: " + status + " " + runtimeStatus;
			return;
		}

		m_RuntimePublishStatus =
			m_PublishLinkedPatterns
				? "WorldSequences published; linked Pattern publication started. Check its status in Composition."
				: "WorldSequences published and linked Sequence source reloaded.";
		m_LinkedSavePending = false;
		m_PublishLinkedPatterns = false;
		m_Status = "Object and linked sources saved. " + status + " " + runtimeStatus;
		return;
	}

	m_Status = "Saved and applied for the next play. " + runtimeStatus + " Log: " + m_PublishLog.string();
}

NS_END

// 호출 위치 · CWorldObjectTool::Render_Detail
vector<uint32_t>& CWorldObjectTool::Emission_Origins(const WORLD_SEQUENCE_TEMPLATE& sequence)
{
	const auto [entry, inserted] = m_EmissionOrigins.try_emplace(sequence.sequenceId);

	if (inserted)
	{
		entry->second.reserve(sequence.objectMotion.EmissionCount());

		// 판단 1. index 항목을 entry->second 끝에 추가해 수집한 순서를 보존한다.
		for (uint32_t index = 0; index < sequence.objectMotion.EmissionCount(); ++index)
		{
			entry->second.push_back(index);
		}
	}

	return entry->second;
}

NS_BEGIN(Client)
// false 값을 m_PreviewPreparationPending에 기록한다. m_Document.Find_ObjectResource에 m_SelectedObject를 인자로 전달한다.
void CWorldObjectTool::Mark_Dirty()
{
	m_EffectPreviewDocument.reset();
	m_PendingEffectPreviewDocument.reset();
	m_PreviewPreparationPending = false;
	m_PlayAfterPreparation = m_Playing;
	m_PristinePatternId.clear();

	// 판단 1. 편집한 ID가 공용 자원이면 영향을 받는 상태에도 변경을 알려야 한다. 개별 인스턴스의 편집과 공용 자원 편집을 구분한다.
	if (const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject))
	{
		for (const auto& id : StateIds(*resource))
		{
			if (const auto* instance = m_Document.Find_Instance(id))
			{
				m_EditedMotionIds.insert(instance->templateId);
			}
		}
	}

	m_ResourceTreeView.valid = false;
	m_Document.Touch();
	m_Dirty = true;
	m_PreviewDirty = m_PreviewActive;
}

// m_PendingEffectInstance, m_PreviewPreparationTargets에 보관한 항목을 비운다.
void CWorldObjectTool::Stop_Preview()
{
	// 판단 1. m_EffectPreviewDocument, m_PendingEffectPreviewDocument의 참조를 해제한다.
	if (m_PreviewActive && m_PreviewLevel && m_PreviewLevel == CLevel_KoukuSaydonArena::Get_Active())
	{
		m_PreviewLevel->Debug_StopWorldObjectPreview();
	}

	m_PreviewLevel = nullptr;
	m_PreviewActive = false;
	m_Playing = false;
	m_PreviewDirty = false;
	m_EffectPreviewDocument.reset();
	m_PendingEffectPreviewDocument.reset();
	m_PendingEffectInstance.clear();
	m_PreviewPreparationTargets.clear();
	m_PreviewPreparationPending = false;
	m_PlayAfterPreparation = false;
}
NS_END

// 호출 위치 · CWorldObjectTool::Preview_Instance
// m_EffectPreviewDocument 조건을 만족하는 경우 *m_EffectPreviewDocument를 반환한다. 그 밖에는 m_Document를 반환한다.
const CWorldSequenceDocument& CWorldObjectTool::Preview_Document() const
{
	return m_EffectPreviewDocument ? *m_EffectPreviewDocument : m_Document;
}

NS_BEGIN(Client)
bool CWorldObjectTool::Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status)
{
	// 판단 1. COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW 상태에 들어온 경우의 동작은 Stop_Preview 호출로 처리한다.
	if (action == COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW)
	{
		Stop_Preview();
		m_ClockMs = 0.f;
		status = "Object preview stopped.";
		return true;
	}

	if (!m_Ready)
	{
		status = "Load Object Resources first.";
		return false;
	}

	if (action == COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW)
	{
		Play_Preview();
		status = m_Playing ? "Playing the selected Object Motion." : m_Status;
		return m_Playing || m_PreviewPreparationPending;
	}

	const auto* instance = m_Document.Find_Instance(m_SelectedInstance);
	auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;
	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
	const bool readOnlyAlias =
		resource && !resource->sequenceInstanceId.empty() && m_SelectedBoxKind != BOX_KIND::ANIMATION;

	if (action != COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION || !sequence || readOnlyAlias ||
		m_CompositionResourceFocused ||
		(m_SelectedBoxKind != BOX_KIND::ANIMATION && m_SelectedBoxKind != BOX_KIND::EFFECT &&
		 m_SelectedBoxKind != BOX_KIND::COLLIDER))
	{
		status = "Select a Motion's Animation, Effect or Collider box to delete.";
		return false;
	}

	HISTORY_SCOPE history(*this);
	const size_t index = m_SelectedBoxKind == BOX_KIND::ANIMATION ? m_SelectedAnimationRow
						 : m_SelectedBoxKind == BOX_KIND::EFFECT  ? m_SelectedEffectRow
																  : m_SelectedColliderRow;
	const bool removed = Remove_TimelineBox(*sequence, m_SelectedBoxKind, index);
	status = m_Status;

	return removed;
}

// 직접 호출 · CDevTool_Manager::Update_WorldObjectAuthoring(AuthoringPreviewUpdate.cpp)
// 게시·편집 이력을 처리하고 유효한 미리보기는 프레임 시간만큼 시계를 진행해 샘플링한다. 끝 시각에 도달하면 진행을 멈춘다.
void CWorldObjectTool::Update(const f32_t seconds, const bool_t active)
{
	Poll_Publish();

	if (!m_HistoryFrameDepth)
	{
		Finish_HistoryGesture();
	}

	if (m_PhysicalScanRunning && m_PhysicalScan.Advance())
	{
		if (m_PhysicalScan.Commit(m_PhysicalAssets, m_PhysicalStatus))
		{
			Rebuild_PhysicalTree();
		}

		m_PhysicalScanRunning = false;
	}

	if (!active || !m_Open || (m_PreviewLevel && m_PreviewLevel != CLevel_KoukuSaydonArena::Get_Active()))
	{
		Stop_Preview();
		return;
	}

	if (m_PreviewPreparationPending)
	{
		const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(m_PreviewPreparationTargets);

		if (probe.iFailedCount || probe.iUnavailableCount)
		{
			m_PreviewPreparationPending = false;
			m_PendingEffectPreviewDocument.reset();
			m_Status = "Object Effect preparation failed. Existing Motion is preserved.";
			return;
		}

		if (!Is_ProductPrewarmTargetActivationReady(probe))
		{
			return;
		}

		m_PreviewPreparationPending = false;

		// 판단 1. m_PendingEffectPreviewDocument에 따라 실행 대상이 갈린다. 이 조건이면 m_PendingEffectPreviewDocument.reset
		// 호출로 진행하고 반대쪽은 m_Playing 갱신을 수행한다.
		if (m_PendingEffectPreviewDocument)
		{
			auto staged = std::move(*m_PendingEffectPreviewDocument);

			m_PendingEffectPreviewDocument.reset();
			Begin_EffectPreview(std::move(staged), m_PendingEffectInstance);
		}
		else
		{
			Seek(m_ClockMs);
			m_Playing = m_PlayAfterPreparation && m_PreviewActive && !m_PreviewDirty;
		}

		return; // Resource preparation time never advances the animation clock.
	}

	if (m_PreviewActive && m_PreviewDirty)
	{
		Seek(m_ClockMs);
	}

	if (!m_Playing || !m_PreviewActive)
	{
		return;
	}

	const float span = PreviewSpanMs();

	m_ClockMs += (std::max)(0.f, seconds) * 1000.f;

	if (span <= 0.f)
	{
		Stop_Preview();
		return;
	}

	if (m_ClockMs >= span)
	{
		m_ClockMs = span;
		m_Playing = false;
	}

	Seek(m_ClockMs);
}
CWorldObjectTool::~CWorldObjectTool()
{
	Stop_Preview();

	if (m_PublishProcess)
	{
		CloseHandle(m_PublishProcess);
	}
}

// 월드 오브젝트 창이 열린 동안 프레임 이력을 관리하고 합성 편집을 표시한다. 창을 닫으면 미리보기도 정지한다.
void CWorldObjectTool::Render()
{
	if (!m_Open)
	{
		return;
	}

	Begin_HistoryFrame();
	m_CompositionResourceFocused = false;
	Render_ColliderPreview();

	const auto* viewport = ImGui::GetMainViewport();
	const ImVec2 origin = viewport ? viewport->WorkPos : ImVec2(0.f, 0.f);
	const ImVec2 available = viewport ? viewport->WorkSize : ImVec2(1600.f, 900.f);
	constexpr float margin = 8.f, gap = 8.f;
	const float width = (std::max)(1.f, available.x - margin * 2.f - gap * 2.f);
	const float height = (std::max)(1.f, available.y - margin * 2.f);
	const float leftWidth = width * .23f, rightWidth = width * .24f;
	const float centerWidth = width - leftWidth - rightWidth;
	const float leftX = origin.x + margin, centerX = leftX + leftWidth + gap;
	const float rightX = centerX + centerWidth + gap, topY = origin.y + margin;
	const ImGuiCond condition = m_ResetLayoutRequested ? ImGuiCond_Always : ImGuiCond_FirstUseEver;

	m_ResetLayoutRequested = false;
	bool editFocused = false;
	const auto beginPane = [&](const char* name, bool& visible, const ImVec2 position, const ImVec2 size)
	{
		ImGui::SetNextWindowPos(position, condition);
		ImGui::SetNextWindowSize(size, condition);

		const bool expanded = ImGui::Begin(name, &visible, ImGuiWindowFlags_MenuBar);

		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsMouseClicked(0))
		{
			m_InteractionRequested = true;
		}

		editFocused |= expanded && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

		if (expanded)
		{
			Render_WindowMenu();
		}

		return expanded;
	};

	if (m_ResourcesOpen)
	{
		if (beginPane(
				"Object Resources###WorldObjectResourcesWindow",
				m_ResourcesOpen,
				{leftX, topY},
				{leftWidth, height}))
		{
			if (m_Ready)
			{
				Render_Resources();
			}
			else
			{
				// 판단 1. ‘Reload Source’에 선택 입력이 들어온 프레임에만 Load_Source을 호출한다.
				if (ImGui::Button("Reload Source"))
				{
					Load_Source();
				}

				ImGui::TextWrapped("%s", m_Status.c_str());
			}

			if (m_Ready)
			{
				Render_EffectResources();
			}

			Render_PhysicalResources();

			if (m_Ready)
			{
				Render_AnimationResources();
			}

			if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
			{
				m_CompositionResourceFocused = m_NativeResourceSelected;
			}
		}

		ImGui::End();
	}

	if (m_SequencerOpen)
	{
		if (beginPane(
				"Object Sequencer###WorldObjectSequencerWindow",
				m_SequencerOpen,
				{centerX, topY + height * .57f},
				{centerWidth, height * .43f}))
		{
			Render_Toolbar();
			Render_SelectedSequence();

			if (auto transfer = Accept_CompositionResourceDropInWindow())
			{
				m_PendingCompositionTransfer = std::move(transfer);
			}
		}

		ImGui::End();
	}

	if (m_DetailOpen)
	{
		if (beginPane("Object Detail###WorldObjectDetailWindow", m_DetailOpen, {rightX, topY}, {rightWidth, height}))
		{
			BOX_DETAIL_INTERACTION interaction;
			CBoxDetail::Render(*this, BOX_DETAIL_HOST::STANDALONE, &interaction);
			editFocused |= interaction.focused;

			if (interaction.drop)
			{
				m_PendingCompositionTransfer = std::move(interaction.drop);
			}
		}

		ImGui::End();
	}

	const auto& io = ImGui::GetIO();
	const COMPOSITION_EDIT_INPUT editInput{
		editFocused,
		io.KeyCtrl,
		io.WantTextInput,
		ImGui::IsAnyItemActive(),
		ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId),
		ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::GetDragDropPayload() != nullptr,
		ImGui::IsKeyPressed(ImGuiKey_C, false),
		ImGui::IsKeyPressed(ImGuiKey_V, false),
		ImGui::IsKeyPressed(ImGuiKey_D, false)};

	if (const auto command = Resolve_CompositionShortcut(editInput))
	{
		m_PendingCompositionEdit = command;
	}

	End_WorkbenchFrame();

	if (!m_ResourcesOpen && !m_SequencerOpen && !m_DetailOpen)
	{
		m_Open = false;
	}

	if (!m_Open)
	{
		Stop_Preview();
	}
}

// 월드 오브젝트 원본을 준비한 경우에만 빠른 변환 편집을 표시한다. 읽기 실패 시 상태를 표시하고 조작을 진행하지 않는다.
void CWorldObjectTool::Render_QuickTransformTuning(const string& objectId, const string& instanceId)
{
	if (!m_Ready && !Load_Source())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
		return;
	}

	HISTORY_SCOPE history(*this);
	const auto* object = m_Document.Find_ObjectResource(objectId);
	const auto* instance = m_Document.Find_Instance(instanceId);
	const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	if (!object || !sequence || sequence->tracks.empty() || sequence->tracks.front().keys.empty())
	{
		ImGui::TextDisabled("The saved hammer Motion is unavailable.");
		return;
	}

	const auto first = sequence->tracks.front().keys.front();
	auto position = first.positionOffset;
	auto rotation = QuaternionEuler(first.rotationQuaternion);

	if (std::abs(first.rotationQuaternion.x) + std::abs(first.rotationQuaternion.z) < .00001f)
	{
		rotation = {
			0.f,
			XMConvertToDegrees(2.f * std::atan2(first.rotationQuaternion.y, first.rotationQuaternion.w)),
			0.f};
	}

	float3_t size{
		object->scale.x * first.scaleMultiplier.x,
		object->scale.y * first.scaleMultiplier.y,
		object->scale.z * first.scaleMultiplier.z};

	ImGui::PushID(instanceId.c_str());
	ImGui::BeginDisabled(m_PublishProcess != nullptr);
	bool changed = ImGui::DragFloat3("Pos (m)", &position.x, .01f);
	changed |= ImGui::DragFloat3("Rotation (deg)", &rotation.x, .25f);
	changed |= ImGui::DragFloat3("Size", &size.x, .01f, .001f, 1000.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);

	if (changed)
	{
		auto candidate = m_Document;
		auto* edited = candidate.Find_Template(instance->templateId);
		const auto translation = XMLoadFloat3(&position) - XMLoadFloat3(&first.positionOffset);
		const auto rotate = XMMatrixTranspose(XMMatrixRotationQuaternion(XMLoadFloat4(&first.rotationQuaternion))) *
							XMMatrixRotationRollPitchYaw(
								XMConvertToRadians(rotation.x),
								XMConvertToRadians(rotation.y),
								XMConvertToRadians(rotation.z));
		const float3_t oldSize{
			object->scale.x * first.scaleMultiplier.x,
			object->scale.y * first.scaleMultiplier.y,
			object->scale.z * first.scaleMultiplier.z};

		for (auto& track : edited->tracks)
		{
			for (auto& key : track.keys)
			{
				XMStoreFloat3(&key.positionOffset, XMLoadFloat3(&key.positionOffset) + translation);
				XMStoreFloat4(
					&key.rotationQuaternion,
					XMQuaternionNormalize(XMQuaternionRotationMatrix(
						XMMatrixRotationQuaternion(XMLoadFloat4(&key.rotationQuaternion)) * rotate)));
				key.scaleMultiplier.x *= size.x / oldSize.x;
				key.scaleMultiplier.y *= size.y / oldSize.y;
				key.scaleMultiplier.z *= size.z / oldSize.z;
			}
		}

		string status;

		if (candidate.Validate(m_MapTargets, m_DeployTargets, status))
		{
			m_Document = std::move(candidate);
			Mark_Dirty();
		}
		else
		{
			m_Status = "Hammer transform refused: " + status + ". Existing draft preserved.";
		}
	}

	ImGui::TextWrapped(
		"This changes the whirlwind Motion only. Save writes pending Object edits to Data. Publish applies WorldSequences and any linked Pattern updates.");

	// 판단 1. ‘Save Object changes’에 선택 입력이 들어온 프레임에만 Save_Source을 호출한다.
	if (ImGui::Button("Save Object changes"))
	{
		Save_Source(false);
	}

	ImGui::SameLine();
	Render_PublishButton();
	ImGui::EndDisabled();
	Render_SaveStatus();
	ImGui::PopID();
}

// 화면의 “Save” 항목의 입력 분기에서 Save_Source를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_BingoSizeTuning()
{
	if (!m_Ready && !Load_Source())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
		return;
	}

	HISTORY_SCOPE history(*this);
	const auto* bomb = m_Document.Find_ObjectResource("world.object.kouku.bingo_bomb.original");
	const auto* hammer = m_Document.Find_ObjectResource("world.object.kouku.bingo_hammer");

	if (!bomb || !hammer)
	{
		ImGui::TextDisabled("Bingo Object settings are unavailable.");
		return;
	}

	float bombSize = bomb->scale.x, hammerSize = hammer->scale.x;
	ImGui::PushID("BingoSizes");
	ImGui::BeginDisabled(m_PublishProcess != nullptr);
	bool changed = ImGui::DragFloat("Bomb Size", &bombSize, .05f, .1f, 50.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
	changed |= ImGui::DragFloat("Hammer Size", &hammerSize, .05f, .05f, 50.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);

	if (changed && std::isfinite(bombSize) && std::isfinite(hammerSize) && bombSize >= .1f && hammerSize >= .05f &&
		bombSize <= 50.f && hammerSize <= 50.f)
	{
		auto candidate = m_Document;
		candidate.Find_ObjectResource(bomb->objectId)->scale = {bombSize, bombSize, bombSize};
		candidate.Find_ObjectResource(hammer->objectId)->scale = {hammerSize, hammerSize, hammerSize};

		// Board warnings keep their authored world footprint and height when the prop grows.
		for (auto& sequence : candidate.Get_Templates())
		{
			if (sequence.sequenceId.starts_with("sequence.kouku.bingo.hammer."))
			{
				for (auto& effect : sequence.effectTracks)
				{
					if (effect.effectTrackId.starts_with("effect.bingo.hammer.warning.original."))
					{
						const float3_t ratio{
							hammer->scale.x / hammerSize,
							hammer->scale.y / hammerSize,
							hammer->scale.z / hammerSize};

						XMStoreFloat3(
							&effect.positionOffset,
							XMLoadFloat3(&effect.positionOffset) * XMLoadFloat3(&ratio));
						XMStoreFloat3(&effect.scale, XMLoadFloat3(&effect.scale) * XMLoadFloat3(&ratio));
					}
				}
			}
		}

		string status;

		if (candidate.Validate(m_MapTargets, m_DeployTargets, status))
		{
			m_Document = std::move(candidate);
			m_ResourceTreeView.valid = false;
			m_Document.Touch();
			m_Dirty = true;
			m_EffectPreviewDocument.reset();
			m_PendingEffectPreviewDocument.reset();
			m_PreviewPreparationPending = false;
			m_PlayAfterPreparation = m_Playing;
			m_PristinePatternId.clear();
			m_PreviewDirty = m_PreviewActive;
		}
		else
		{
			m_Status = "Bingo sizes refused: " + status + ". Existing draft preserved.";
		}
	}

	// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 Save_Source을 호출한다.
	if (ImGui::Button("Save"))
	{
		Save_Source(false);
	}

	ImGui::SameLine();
	Render_PublishButton();
	ImGui::SameLine();

	if (ImGui::Button("Reload Saved") && !m_Dirty)
	{
		Load_Source();
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered() && m_Dirty)
	{
		ImGui::SetTooltip("Save pending Object edits before reloading.");
	}

	ImGui::TextDisabled("Bomb hits stay on five cells. Save and Publish Kouku to update the Server hammer hit size.");
	ImGui::TextDisabled(
		"Save writes pending World Object edits to Data. Publish applies the saved files for the next play.");
	ImGui::EndDisabled();
	Render_SaveStatus();
	ImGui::PopID();
}

// false 값을 m_CompositionResourceFocused에 기록한다.
void CWorldObjectTool::Begin_WorkbenchFrame()
{
	m_CompositionResourceFocused = false;

	if (!m_Open)
	{
		Open();
	}
	else if (
		!m_Ready && !m_Dirty && m_SourceLoadDeferred &&
		CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::KOUKUSAYDON_ARENA) &&
		CLevel_KoukuSaydonArena::Get_Active())
	{
		Load_Source();
	}

	Begin_HistoryFrame();
}

void CWorldObjectTool::Render_ContentPane(const COMPOSITION_WORKBENCH_PANE pane)
{
	Begin_WorkbenchPane(pane);

	// 판단 1. COMPOSITION_WORKBENCH_PANE::SEQUENCER은 Render_SelectedSequence,
	// COMPOSITION_WORKBENCH_PANE::TOOLBAR은 Render_Toolbar에서 처리한다.
	switch (pane)
	{
	case COMPOSITION_WORKBENCH_PANE::ACTIONS:
		if (m_Ready)
		{
			Render_Resources(true);
		}
		else
		{
			Render_Toolbar();
		}
		break;
	case COMPOSITION_WORKBENCH_PANE::RESOURCES:
		if (ImGui::BeginTabBar("##ObjectResourceCategories"))
		{
			// 판단 1-1. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
			if (ImGui::BeginTabItem("Effect"))
			{
				if (m_Ready)
				{
					Render_EffectResources();
				}
				else
				{
					ImGui::TextDisabled("Load Object Resources to list Effects.");
				}

				ImGui::EndTabItem();
			}

			if (ImGui::BeginTabItem("Physical"))
			{
				Render_PhysicalResources();
				ImGui::EndTabItem();
			}

			if (ImGui::BeginTabItem("Animation"))
			{
				if (m_Ready)
				{
					Render_AnimationResources();
				}
				else
				{
					ImGui::TextDisabled("Load Object Resources to list Animations.");
				}

				ImGui::EndTabItem();
			}

			ImGui::EndTabBar();
		}
		break;
	case COMPOSITION_WORKBENCH_PANE::SEQUENCER:
		Render_SelectedSequence();
		break;
	case COMPOSITION_WORKBENCH_PANE::TOOLBAR:
		Render_Toolbar();
		break;
	case COMPOSITION_WORKBENCH_PANE::PREVIEW:
		ImGui::TextUnformatted("Object Motion Preview");
		ImGui::TextDisabled("Playback elapsed: %.0f ms%s", m_ClockMs, m_Playing ? " (playing)" : "");
		if (!m_PreviewStatus.empty())
		{
			ImGui::TextWrapped("%s", m_PreviewStatus.c_str());
		}
		if (!m_PreviewActive)
		{
			ImGui::TextWrapped(
				"Select a Motion and use Play in Sequencer. Selecting a parent lists its linked Motion tracks.");
		}
		break;
	case COMPOSITION_WORKBENCH_PANE::BOSS_PATTERN:
		ImGui::TextWrapped(
			"Object motion and Collider rows are shared by every action using that stable Object/Motion ID. Result logic belongs to the action that places the object.");
		break;
	default:
		break;
	}

	ImGui::PopID();
}

// 독립 창은 외곽 Render가 이미 preview와 포커스를 처리한다. Map/시퀀서는 도메인의 패널 ID 범위를 먼저 연다.
void CWorldObjectTool::Render_SelectedBoxDetail(BOX_DETAIL_HOST host)
{
	// 판단 1. BOX_DETAIL_HOST::WORKBENCH 상태에 들어온 경우의 동작은 Begin_WorkbenchPane 호출로 처리한다.
	if (host == BOX_DETAIL_HOST::WORKBENCH)
	{
		Begin_WorkbenchPane(COMPOSITION_WORKBENCH_PANE::DETAILS);
	}

	if (m_Ready)
	{
		Render_Detail();
	}
	else
	{
		ImGui::TextDisabled("Load Object Resources to edit an object.");
	}

	if (host == BOX_DETAIL_HOST::WORKBENCH)
	{
		ImGui::PopID();
	}
}

// m_PendingCompositionEdit에 보관한 참조를 해제한다.
void CWorldObjectTool::End_WorkbenchFrame()
{
	// 판단 1. m_TimelineDrag를 초기화해 이 객체가 보유한 값을 해제한다.
	Commit_TimelineDrag();

	if (m_TimelineDrag && !ImGui::IsMouseDown(0))
	{
		m_TimelineDrag.reset();
	}

	const auto command = m_PendingCompositionEdit;
	auto transfer = std::move(m_PendingCompositionTransfer);

	m_PendingCompositionEdit.reset();

	if (transfer)
	{
		Insert_CompositionTransfer(transfer, m_Status);
	}
	else if (command)
	{
		Execute_CompositionEdit(*command, m_Status);
	}

	End_HistoryFrame();
}

// 호출 위치 · CWorldObjectTool::End_WorkbenchFrame
// 입력 command와 capture, status를 Dispatch_CompositionEdit에 전달한다.
bool CWorldObjectTool::Execute_CompositionEdit(const COMPOSITION_EDIT_COMMAND command, string& status)
{
	HISTORY_SCOPE history(*this);

	if (!m_Ready || m_PublishProcess)
	{
		status = m_Status = "Load Object Resources and wait for any active publish before editing.";
		return false;
	}

	// 판단 1. 박스에서 온 복제는 현재 Motion 안에서만 처리한다. 거부된 박스를 부모 Motion 복제로 해석하면 안 된다.
	if (command == COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION && !m_CompositionResourceFocused &&
		m_SelectedBoxKind != BOX_KIND::NONE)
	{
		const auto* instance = m_Document.Find_Instance(m_SelectedInstance);
		auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

		if (!sequence)
		{
			status = m_Status = "Select a box in an available Motion.";
			return false;
		}

		bool duplicated = false;

		switch (m_SelectedBoxKind)
		{
		case BOX_KIND::ANIMATION:
			duplicated = Duplicate_TimelineBox(*sequence, true, m_SelectedAnimationRow);
			break;
		case BOX_KIND::EFFECT:
			duplicated = Duplicate_TimelineBox(*sequence, false, m_SelectedEffectRow);
			break;
		case BOX_KIND::COLLIDER:
			duplicated = Duplicate_ColliderTrack(*sequence, m_SelectedColliderRow);
			break;
		default:
			m_Status = "Select an Animation, Effect or Collider box to duplicate it.";
			break;
		}

		status = m_Status;
		return duplicated;
	}

	const auto capture = [&](string& reason) -> COMPOSITION_TRANSFER
	{
		if (m_CompositionResourceFocused || (m_NativeResourceSelected && m_SelectedBoxKind == BOX_KIND::NONE))
		{
			reason =
				"Drag the selected Effect or Animation into the destination Sequencer. Copy/Duplicate here never copies the previously selected Object Motion.";
			return {};
		}

		if (m_SelectedInstance.empty() && (m_SelectedResources.size() != 1u || !m_SelectedFolder.empty()))
		{
			reason = "Select one model Object or one Motion to copy.";
			return {};
		}

		return Capture_CompositionObject(m_SelectedObject, m_SelectedInstance, reason);
	};
	const bool result = Dispatch_CompositionEdit(
		command,
		capture,
		[&](const COMPOSITION_TRANSFER& value, string& reason)
		{
			return Insert_CompositionTransfer(value, reason);
		},
		[&](string& reason)
		{
			const auto value = std::dynamic_pointer_cast<const COMPOSITION_WORLD_OBJECT_TRANSFER>(capture(reason));

			return value && Paste_CompositionObject(*value, true, reason);
		},
		status);

	m_Status = status;

	return result;
}

// 입력 status와 false를 Append_CompositionAnimationResource에 전달한다.
bool CWorldObjectTool::Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status)
{
	HISTORY_SCOPE history(*this);

	// 판단 1. 게시가 진행되는 동안 구성 전송으로 같은 편집 문서를 바꾸지 않도록, 준비 상태와 게시 작업을 확인한 뒤 삽입한다.
	if (!m_Ready || m_PublishProcess)
	{
		status = m_Status = "Load Object Resources and wait for any active publish before editing.";
		return false;
	}

	bool result = false;

	if (const auto object = std::dynamic_pointer_cast<const COMPOSITION_WORLD_OBJECT_TRANSFER>(transfer))
	{
		result = Paste_CompositionObject(*object, false, status);
	}
	else if (const auto effects = std::dynamic_pointer_cast<const COMPOSITION_EFFECT_TRANSFER>(transfer))
	{
		result = Insert_CompositionEffects(*effects, status);
	}
	else if (const auto animation = std::dynamic_pointer_cast<const COMPOSITION_ANIMATION_TRANSFER>(transfer))
	{
		result = Append_CompositionAnimationResource(animation->resource, false, status);
	}
	else
	{
		status = "This resource cannot be pasted into an Object Motion. Existing draft preserved.";
	}

	m_Status = status;

	return result;
}

// 호출 위치 · CWorldObjectTool::Append_CompositionAnimationResource
// m_Document.Find_ObjectResource에 m_SelectedObject를 인자로 전달한다.
bool CWorldObjectTool::Can_AppendCompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE& animation, const bool replace, string& status) const
{
	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);

	if (replace || !resource || m_SelectedInstance.empty() || resource->modelAssetId != animation.strModelAssetId ||
		!resource->animated || animation.strRuntimeClip.empty() || animation.strEndPolicy != "EXACT" ||
		(!animation.strSourceAssetId.empty() && animation.strSourceAssetId != resource->modelAssetId &&
		 animation.strSourceAssetId != resource->animationSetAssetId))
	{
		status =
			"Select a Motion on the same animated model/clip package. Object transfer appends clips; it does not replace the model.";
		return false;
	}

	return true;
}

// 호출 위치 · CWorldObjectTool::Insert_CompositionTransfer
// Can_AppendCompositionAnimationResource(animation, replace, status) 검사를 통과하지 못한 경우 false를 반환한다. animation.strRuntimeClip 값을 m_SelectedAnimationClip에 대응시켜 기록한다.
bool CWorldObjectTool::Append_CompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE& animation, const bool replace, string& status)
{
	HISTORY_SCOPE history(*this);

	if (!Can_AppendCompositionAnimationResource(animation, replace, status))
	{
		return false;
	}

	const auto previous = m_SelectedAnimationClip;

	Refresh_AnimationResources();

	const auto clip = std::find_if(
		m_AnimationResources.begin(),
		m_AnimationResources.end(),
		[&](const auto& row)
		{
			return row.clipName == animation.strRuntimeClip;
		});

	// 판단 1. 애니메이션 목록이 준비됐더라도 요청한 클립이 현재 목록에 있어야 문서에 유효한 참조를 추가할 수 있다.
	if (!m_AnimationCatalogReady || clip == m_AnimationResources.end() ||
		(animation.iDurationMs && double(animation.iDurationMs) != std::ceil(clip->durationMs)))
	{
		m_SelectedAnimationClip = previous;
		status =
			"The transferred animation must exist on this model and use its exact native duration. Existing Motion preserved.";
		return false;
	}

	m_SelectedAnimationClip = animation.strRuntimeClip;

	const bool result = Append_SelectedAnimation();

	if (!result)
	{
		m_SelectedAnimationClip = previous;
	}
	else
	{
		Stop_Preview();
	}

	status = m_Status;

	return result;
}

bool CWorldObjectTool::Consume_ServerPlayRequest(string& patternId, uint32_t& sourceRevision)
{
	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_PendingServerPatternId.empty())
	{
		return false;
	}

	patternId = std::move(m_PendingServerPatternId);
	m_PendingServerPatternId.clear();
	sourceRevision = m_PendingServerSourceRevision;
	m_PendingServerSourceRevision = 0u;

	return true;
}

// 입력 objectId와 status를 m_Document.Capture_ObjectBundle에 전달한다.
COMPOSITION_TRANSFER CWorldObjectTool::Capture_CompositionObject(
	const string& objectId, const string& motionId, string& status) const
{
	auto bundle = std::make_shared<WORLD_SEQUENCE_OBJECT_BUNDLE>();

	if (!m_Document.Capture_ObjectBundle(
			objectId,
			motionId.empty() ? vector<string>{} : vector<string>{motionId},
			*bundle,
			status))
	{
		return {};
	}

	auto transfer = std::make_shared<COMPOSITION_WORLD_OBJECT_TRANSFER>();
	transfer->bundle = std::move(bundle);
	transfer->selectedMotionsOnly = !motionId.empty();
	transfer->label = transfer->bundle->resource.displayName;

	// 판단 1. 모든 오브젝트에 모션이 있는 것은 아니다. 모션 ID가 지정된 경우에만 그 인스턴스와 시퀀스 참조를 함께 캡처한다.
	if (!motionId.empty())
	{
		if (const auto* instance = m_Document.Find_Instance(motionId))
		{
			if (const auto* sequence = m_Document.Find_Template(instance->templateId))
			{
				transfer->label = sequence->displayName;
			}
		}
	}

	return transfer;
}

// 호출 위치 · CWorldObjectTool::Execute_CompositionEdit
// m_SelectedResources.size() 값이 1u 초과인 경우 false를 반환한다. true 값을 m_DetailOpen에 기록한다. Select_Object에 pasted.objectId를 인자로 전달한다.
bool CWorldObjectTool::Paste_CompositionObject(
	const COMPOSITION_WORLD_OBJECT_TRANSFER& transfer, const bool duplicate, string& status)
{
	// 판단 1. transfer.bundle의 멤버 resource에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!transfer.bundle)
	{
		status = "The copied Object snapshot is unavailable. Existing draft preserved.";
		return false;
	}

	if (m_SelectedResources.size() > 1u)
	{
		status = "Select one destination Object. Paste separately to give each Object its own Motions.";
		return false;
	}

	const auto* selected = m_Document.Find_ObjectResource(m_SelectedObject);
	const auto& source = transfer.bundle->resource;
	string destination, parent;

	if (selected && (!duplicate || transfer.selectedMotionsOnly) &&
		(transfer.selectedMotionsOnly || selected->objectId != source.objectId))
	{
		destination = selected->objectId;
	}

	if (destination.empty())
	{
		if (!m_SelectedFolder.empty())
		{
			parent = m_SelectedFolder;
		}
		else if (selected)
		{
			parent = selected->parentId;
		}
		else if (m_Document.Find_ObjectFolder(source.parentId) || m_Document.Find_ObjectResource(source.parentId))
		{
			parent = source.parentId;
		}
	}

	auto bundle = *transfer.bundle;

	if (duplicate && transfer.selectedMotionsOnly)
	{
		for (auto& sequence : bundle.templates)
		{
			sequence.displayName =
				sequence.displayName.size() <= 121u ? sequence.displayName + " (Copy)" : "Motion Copy";
		}
	}

	const auto name = source.displayName.size() <= 121u ? source.displayName + " (Copy)" : "Object Copy";
	WORLD_SEQUENCE_PASTE_RESULT pasted;

	if (!m_Document
			 .Paste_ObjectBundle(bundle, destination, name, parent, m_MapTargets, m_DeployTargets, pasted, status))
	{
		return false;
	}

	// No preview/selection changes occur until the complete candidate is accepted.
	Select_Object(pasted.objectId);

	if (transfer.selectedMotionsOnly && !pasted.rootMotionIds.empty())
	{
		Select_State(pasted.rootMotionIds.front());
	}

	m_ObjectSearch[0] = 0;
	Reveal_Resource(pasted.objectId);
	m_RevealResourceParents.insert(pasted.objectId);
	m_SequencerOpen = m_DetailOpen = true;
	Mark_Dirty();
	status =
		"Pasted an independent copy. Model, clips, emissions and capture Collider are preserved; edit this copy and Save.";

	return true;
}

// candidate의 내용을 m_Document로 이동해 보관한다. 입력 status와 row.resourceKind, row.resourceId를 ResolveTransferredEffectDuration에 전달한다.
bool CWorldObjectTool::Insert_CompositionEffects(const COMPOSITION_EFFECT_TRANSFER& transfer, string& status)
{
	const auto* instance = Effect_TargetInstance();
	const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	// 판단 1. m_ClockMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!sequence || transfer.items.empty() || !std::isfinite(m_ClockMs) || m_ClockMs < 0.f ||
		m_ClockMs > sequence->durationMs)
	{
		status = "Select a Motion and place its playhead inside the Motion before pasting Effects.";
		return false;
	}

	const auto instanceId = instance->instanceId;
	auto candidate = m_Document;
	auto* edited = candidate.Find_Template(sequence->sequenceId);
	const size_t firstEffect = edited->effectTracks.size();
	const auto startMs = static_cast<uint32_t>(m_ClockMs);
	WORLD_OBJECT_TRAVEL_DRAFT travel;
	string reason;
	const bool preserveTravel = ObjectTravel::Read(*edited, false, travel, reason);

	// 판단 2. edited->effectTracks에 넣을 값은 transfer.items의 각 항목에서 가져온다.
	for (const auto& item : transfer.items)
	{
		if (!item.followOwner || !item.inheritOwnerRotation)
		{
			status =
				"Cross-owner Effect paste requires a following root Effect with owner rotation; absolute placement, snapshots and World rotation cannot be preserved.";
			return false;
		}

		if (uint64_t(startMs) + item.startMs > edited->durationMs)
		{
			status = "Pasted Effect starts after the Motion ends. Extend the Motion or move its playhead first.";
			return false;
		}

		WORLD_SEQUENCE_EFFECT_TRACK row;
		uint32_t serial = 1u;

		do
		{
			row.effectTrackId = "effect." + std::to_string(serial++);
		} while (std::any_of(
			edited->effectTracks.begin(),
			edited->effectTracks.end(),
			[&](const auto& existing)
			{
				return existing.effectTrackId == row.effectTrackId;
			}));

		row.slotId = instance->bindings.front().slotId;
		row.resourceKind = item.resourceKind;
		row.resourceId = item.resourceId;
		row.timing = "TIME";
		row.startMs = startMs + item.startMs;
		row.durationMs = item.durationMs;

		if (!row.durationMs &&
			!ResolveTransferredEffectDuration(row.resourceKind, row.resourceId, row.durationMs, status))
		{
			return false;
		}

		row.positionOffset = {item.position[0], item.position[1], item.position[2]};
		row.rotationDegrees = {item.rotationDegrees[0], item.rotationDegrees[1], item.rotationDegrees[2]};
		row.scale = {item.scale[0], item.scale[1], item.scale[2]};
		row.bone = item.bone;
		row.followObject = item.followOwner;
		row.inheritObjectRotation = item.inheritOwnerRotation;
		row.fitEffectToDuration = item.fitToDuration;
		row.loopEffectToDuration = item.loopToDuration;
		edited->effectTracks.push_back(std::move(row));
	}

	if (preserveTravel)
	{
		WORLD_SEQUENCE_TEMPLATE rebuilt;

		if (!ObjectTravel::Build(*edited, travel, rebuilt, status))
		{
			return false;
		}

		*edited = std::move(rebuilt);
	}

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, status))
	{
		status = "Effect paste refused: " + status + ". Existing draft preserved.";
		return false;
	}

	Stop_Preview();
	m_Document = std::move(candidate);
	m_SelectedInstance = instanceId;
	m_SelectedEffectRow = firstEffect;
	m_SelectedBoxKind = BOX_KIND::EFFECT;
	Mark_Dirty();
	status =
		"Pasted Effects at the playhead with their original timing, transform and attachment policies. Save to keep them.";

	return true;
}

// true 값을 m_PreviewActive에 기록한다. 0.f 값을 m_ClockMs에 대응시켜 기록한다.
bool CWorldObjectTool::Begin_Preview()
{
	if (m_ServerPreparationPending || CKoukuSaydonPatternTestService::Get().Get_Snapshot().Is_InFlight())
	{
		m_Status = "Stop Server Play before previewing an Object draft.";
		return false;
	}

	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. level의 멤버 Debug_BeginWorldObjectPreview에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!level)
	{
		m_Status = "World object preview requires the active KoukuSaydon arena.";
		return false;
	}

	if (const auto* group = Preview_Group())
	{
		if (SpanMs() <= 0.f)
		{
			Stop_Preview();
			m_ClockMs = 0.f;
			m_Status = m_PreviewStatus = "All group motions are disabled.";
			return false;
		}

		if (!Prepare_PreviewEffects(Preview_Document(), group->objectId) ||
			!level->Debug_BeginWorldObjectPreview(
				Preview_Document(),
				group->objectId,
				m_Status,
				m_PreviewAtCharacter,
				m_PreviewAtCharacter ? nullopt : m_CompositionPreviewPlacement))
		{
			return false;
		}

		m_PreviewLevel = level;
		m_PreviewActive = true;
		m_PreviewDirty = false;
		return true;
	}

	const auto* instance = Preview_Instance();

	if (!instance)
	{
		m_Status = "Choose an enabled Default Motion or select a connected Motion.";
		return false;
	}

	if (!Prepare_PreviewEffects(Preview_Document(), instance->instanceId) ||
		!level->Debug_BeginWorldObjectPreview(
			Preview_Document(),
			instance->instanceId,
			m_Status,
			m_PreviewAtCharacter,
			m_PreviewAtCharacter ? nullopt : m_CompositionPreviewPlacement))
	{
		return false;
	}

	m_PreviewLevel = level;
	m_PreviewActive = true;
	m_PreviewDirty = false;

	return true;
}

// effects가 비어 있는 경우 true를 반환한다. false 값을 m_PreviewPreparationPending에 기록한다. 입력 targetId를 document.Find_ObjectResource에 전달한다. document가 해당 처리를 맡는다.
bool CWorldObjectTool::Prepare_PreviewEffects(const CWorldSequenceDocument& document, const string& targetId)
{
	vector<string> instances{targetId};

	if (const auto* group = document.Find_ObjectResource(targetId); group && !group->motionInstanceIds.empty())
	{
		instances = group->motionInstanceIds;
	}

	set<string> visited, effects;

	for (size_t index = 0; index < instances.size(); ++index)
	{
		const auto* instance = document.Find_Instance(instances[index]);

		// 판단 1. visited의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!instance || !instance->enabled || !visited.insert(instance->instanceId).second)
		{
			continue;
		}

		if (const auto* sequence = document.Find_Template(instance->templateId))
		{
			for (const auto& effect : sequence->effectTracks)
			{
				if (effect.resourceKind == "V1_EFFECT")
				{
					effects.insert(effect.resourceId);
				}
			}
		}

		if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			instances.push_back(instance->nextMotionId);
		}
	}

	m_PreviewPreparationPending = false;
	m_PreviewPreparationTargets.assign(effects.begin(), effects.end());

	if (effects.empty())
	{
		return true;
	}

	vector<string> queued;

	if (!CEffectPresentationService::Queue_ProductTargets_Priority(m_PreviewPreparationTargets, queued, m_Status))
	{
		return false;
	}

	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(m_PreviewPreparationTargets);

	if (probe.iFailedCount || probe.iUnavailableCount)
	{
		m_Status = "Object Effect preparation failed. Existing preview and Motion are preserved.";
		return false;
	}

	if (Is_ProductPrewarmTargetActivationReady(probe))
	{
		return true;
	}

	m_PreviewPreparationPending = true;
	m_Status = "Preparing Object Effects. Playback will start when the selected resources are ready.";

	return false;
}

// staged의 내용을 m_EffectPreviewDocument로 이동해 보관한다. 0.f 값을 m_ClockMs에 대응시켜 기록한다.
bool CWorldObjectTool::Begin_EffectPreview(CWorldSequenceDocument staged, const string& instanceId)
{
	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. level의 멤버 Debug_BeginWorldObjectPreview에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!level)
	{
		m_Status = "Effect preview requires the active KoukuSaydon arena.";
		return false;
	}

	const auto* group = Preview_Group();

	if (!level->Debug_BeginWorldObjectPreview(
			staged,
			group ? group->objectId : instanceId,
			m_Status,
			m_PreviewAtCharacter,
			m_PreviewAtCharacter ? nullopt : m_CompositionPreviewPlacement))
	{
		return false;
	}

	m_EffectPreviewDocument = std::move(staged);
	m_PreviewLevel = level;
	m_PreviewActive = true;
	m_PreviewDirty = false;
	m_ClockMs = 0.f;
	m_Playing = m_PlayAfterPreparation;
	m_Status = "Playing the model and selected Effect together. Append commits the Effect to this Motion.";

	return true;
}

// true 값을 m_PlayAfterPreparation에 기록한다. 0.f 값을 m_ClockMs에 대응시켜 기록한다.
void CWorldObjectTool::Play_Preview()
{
	m_PlayAfterPreparation = true;

	if (m_ClockMs >= PreviewSpanMs())
	{
		m_ClockMs = 0.f;
	}

	Seek(m_ClockMs);
	m_Playing = m_PreviewActive && !m_PreviewPreparationPending && !m_PreviewDirty;
}

// true 값을 m_PreviewAtCharacter에 기록한다. 0.f 값을 m_ClockMs에 대응시켜 기록한다.
void CWorldObjectTool::Play_AtPlayer()
{
	Stop_Preview();
	m_PreviewAtCharacter = true;
	m_ClockMs = 0.f;
	Play_Preview();
}

vector<string> CWorldObjectTool::Server_ColliderMotionIds() const
{
	// 판단 1. ids에서 조건에 맞는 항목만 골라 제거하고 나머지 항목은 유지한다.
	vector<string> ids;

	if (const auto* group = Preview_Group())
	{
		ids = StateIds(*group);
	}
	else if (const auto* instance = Preview_Instance())
	{
		ids.push_back(instance->instanceId);
	}

	std::erase_if(
		ids,
		[&](const auto& id)
		{
			const auto* instance = m_Document.Find_Instance(id);
			const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

			return !instance || !instance->enabled || !sequence || sequence->colliderTracks.empty();
		});

	return ids;
}

// candidates의 내용을 m_ServerPatterns로 이동해 보관한다. source.iRevision 값을 m_ServerSourceRevision에 대응시켜 기록한다.
bool CWorldObjectTool::Refresh_ServerPlayPatterns(const vector<string>& motionIds)
{
	CKoukuSaydonCompositionDocument saved;

	if (!saved.Reload(m_ServerPlayStatus))
	{
		return false;
	}

	const auto& source = saved.Get_LastGood();
	vector<pair<string, string>> candidates;

	// 판단 1. candidates에 넣을 값은 source.Patterns의 각 항목에서 가져온다.
	for (const auto& pattern : source.Patterns)
	{
		if (!pattern.strLoadError.empty())
		{
			continue;
		}

		const bool containsAll = std::all_of(
			motionIds.begin(),
			motionIds.end(),
			[&](const auto& motionId)
			{
				return std::any_of(
					pattern.WorldOccurrences.begin(),
					pattern.WorldOccurrences.end(),
					[&](const auto& occurrence)
					{
						const auto world = std::find_if(
							source.Worlds.begin(),
							source.Worlds.end(),
							[&](const auto& value)
							{
								return value.strWorldId == occurrence.strWorldId;
							});

						// 판단 1-1. source.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
						if (world == source.Worlds.end())
						{
							return false;
						}

						if (world->strSequenceInstanceId == motionId)
						{
							return true;
						}

						const auto* group = m_Document.Find_ObjectResource(world->strSequenceInstanceId);

						return group &&
							   std::find(group->motionInstanceIds.begin(), group->motionInstanceIds.end(), motionId) !=
								   group->motionInstanceIds.end();
					});
			});

		if (containsAll)
		{
			candidates.emplace_back(pattern.strPatternId, pattern.strDisplayName);
		}
	}

	m_ServerPatterns = std::move(candidates);
	m_ServerSourceRevision = source.iRevision;

	if (std::none_of(
			m_ServerPatterns.begin(),
			m_ServerPatterns.end(),
			[&](const auto& row)
			{
				return row.first == m_ServerPatternId;
			}))
	{
		m_ServerPatternId = m_ServerPatterns.empty() ? string{} : m_ServerPatterns.front().first;
	}

	m_ServerPlayStatus =
		m_ServerPatterns.empty()
			? "Append this Motion to a saved Composition pattern, then publish it for Server collision playback."
			: string{};

	return true;
}

// 화면의 “Refresh” 항목의 입력 분기에서 Refresh_ServerPlayPatterns를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_ServerPlayControls()
{
	const auto ids = Server_ColliderMotionIds();

	if (ids.empty())
	{
		return;
	}

	string scope;

	for (const auto& id : ids)
	{
		scope += id + "|";
	}

	scope += std::to_string(m_SavedGeneration);

	if (scope != m_ServerPlayScope)
	{
		m_ServerPlayScope = scope;
		(void)Refresh_ServerPlayPatterns(ids);
	}

	ImGui::SeparatorText("Server Collision Playback");

	const auto selected = std::find_if(
		m_ServerPatterns.begin(),
		m_ServerPatterns.end(),
		[&](const auto& row)
		{
			return row.first == m_ServerPatternId;
		});

	// 판단 1. ‘Saved Pattern’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Saved Pattern",
			selected == m_ServerPatterns.end() ? "No connected pattern" : selected->second.c_str()))
	{
		for (const auto& row : m_ServerPatterns)
		{
			if (ImGui::Selectable((row.second + "##" + row.first).c_str(), row.first == m_ServerPatternId))
			{
				m_ServerPatternId = row.first;
			}
		}

		ImGui::EndCombo();
	}

	ImGui::SameLine();

	if (ImGui::Button("Refresh##ObjectServerPatterns"))
	{
		(void)Refresh_ServerPlayPatterns(ids);
	}

	const auto& test = CKoukuSaydonPatternTestService::Get().Get_Snapshot();
	ImGui::BeginDisabled(
		m_Dirty || m_PublishProcess || m_ServerPatternId.empty() || m_ServerPreparationPending || test.Is_InFlight());

	if (ImGui::Button("Play (with Collisions)"))
	{
		const auto selectedId = m_ServerPatternId;

		if (!Matches_SourceBaseline())
		{
			m_ServerPlayStatus = m_Status;
		}
		else if (
			Refresh_ServerPlayPatterns(ids) && std::any_of(
												   m_ServerPatterns.begin(),
												   m_ServerPatterns.end(),
												   [&](const auto& row)
												   {
													   return row.first == selectedId;
												   }))
		{
			Stop_Preview();
			m_ServerPreparationPending = true;
			m_PendingServerPatternId = selectedId;
			m_PendingServerSourceRevision = m_ServerSourceRevision;
			m_ServerPlayStatus = "Preparing the saved pattern for Server collision playback.";
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Stop Server Play"))
	{
		m_ServerStopRequested = true;
	}

	if (m_Dirty)
	{
		ImGui::TextWrapped(
			"Save the Object before Server Play. The saved pattern supplies its placement and all connected actors.");
	}
	else
	{
		ImGui::TextWrapped(
			"Server Play uses the selected saved pattern, including its World box placements. Collision damage and hook capture are evaluated by the Server. Visual Play above previews the current draft.");
	}

	if (!m_ServerPlayStatus.empty())
	{
		ImGui::TextWrapped("%s", m_ServerPlayStatus.c_str());
	}

	if (test.strRequestedPatternId == m_ServerPatternId && test.eState != KOUKU_SAYDON_PATTERN_TEST_STATE::IDLE)
	{
		ImGui::TextDisabled("Server: %s", Describe_KoukuSaydonPatternTestState(test.eState));
		ImGui::TextWrapped("%s", test.strStatus.c_str());
	}
}

// 호출 위치 · CWorldObjectTool::Server_ColliderMotionIds
// document.Find_ObjectResource에 m_SelectedObject를 인자로 전달한다.
const WORLD_SEQUENCE_INSTANCE* CWorldObjectTool::Preview_Instance() const
{
	if (Preview_Group())
	{
		return nullptr;
	}

	const auto& document = Preview_Document();
	const auto* resource = document.Find_ObjectResource(m_SelectedObject);
	const auto* instance = document.Find_Instance(
		m_SelectedInstance.empty() && resource ? resource->defaultMotionInstanceId : m_SelectedInstance);

	return instance && instance->enabled ? instance : nullptr;
}

// 호출 위치 · CWorldObjectTool::Play_Preview
// 탐색할 밀리초를 미리보기 길이 안으로 제한하고 필요하면 새 재생을 준비해 해당 시각을 샘플링한다.
void CWorldObjectTool::Seek(const f32_t clockMs)
{
	// 판단 1. 준비·샘플 실패는 재생 상태에 반영한다.
	m_ClockMs = (std::clamp)(clockMs, 0.f, PreviewSpanMs());

	if ((!m_PreviewActive || m_PreviewDirty) && !Begin_Preview())
	{
		m_Playing = false;
		return;
	}

	if (!m_PreviewLevel->Debug_SampleWorldObjectPreview(m_ClockMs, m_PreviewStatus))
	{
		m_Status = m_PreviewStatus;
		Stop_Preview();
	}
}

f32_t CWorldObjectTool::SpanMs() const
{
	// 판단 1. 현재 미리보기 그룹 또는 단일 인스턴스의 시퀀스 길이와 재생 속도로 표현 구간의 전체 길이를 밀리초로 계산한다.
	const auto& document = Preview_Document();

	if (const auto* group = Preview_Group())
	{
		float span = 0.f;

		for (const auto& id : group->motionInstanceIds)
		{
			const auto* instance = document.Find_Instance(id);
			const auto* sequence =
				instance && instance->enabled ? document.Find_Template(instance->templateId) : nullptr;

			if (sequence)
			{
				span = (std::max)(span,
								  static_cast<float>(instance->startDelayMs) +
									  static_cast<float>(sequence->PresentationSpanMs()) /
										  (std::max)(.05f, instance->playbackSpeed));
			}
		}

		return span;
	}

	const auto* instance = Preview_Instance();
	const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

	return !sequence ? 0.f
					 : static_cast<float>(instance->startDelayMs) + static_cast<float>(sequence->PresentationSpanMs()) /
																		(std::max)(.05f, instance->playbackSpeed);
}

f32_t CWorldObjectTool::PreviewSpanMs() const
{
	// 판단 1. 선택한 미리보기 그룹의 모션을 반영해 표시할 재생 길이를 밀리초로 결정한다.
	if (const auto* group = Preview_Group())
	{
		for (const auto& id : group->motionInstanceIds)
		{
			if (const auto* member = Preview_Document().Find_Instance(id);
				member && member->enabled && member->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP)
			{
				return (std::max)(SpanMs(), static_cast<float>(CWorldSequenceDocument::MAX_DURATION_MS));
			}
		}
	}

	const auto* instance = Preview_Instance();

	if (instance && (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP ||
					 instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT))
	{
		return (std::max)(SpanMs(), static_cast<float>(CWorldSequenceDocument::MAX_DURATION_MS));
	}

	return SpanMs();
}

// id 값을 m_SelectedObject에 기록한다. 0.f 값을 m_ClockMs에 대응시켜 기록한다.
void CWorldObjectTool::Select_Object(const string& id)
{
	m_NativeResourceSelected = false;
	m_SelectedBoxKind = BOX_KIND::NONE;
	Stop_Preview();
	m_SelectedObject = id;
	m_SelectedInstance.clear();
	m_ClockMs = 0.f;
	m_SelectedFolder.clear();
	m_SelectedResources.clear();

	if (!id.empty())
	{
		m_SelectedResources.insert(id);
	}

	m_ResourceSelectionAnchor = id;

	// 판단 1. 같은 객체를 다시 선택하는 것과 미리보기 대상 교체를 구별한다. 대상 ID가 바뀐 경우에만 이전 미리보기 상태를 전환한다.
	if (id != m_CompositionPreviewObjectId)
	{
		m_CompositionPreviewPlacement.reset();
		m_CompositionPreviewObjectId.clear();
	}

	m_SelectedGroup.clear();

	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);

	if (resource)
	{
		m_ResourceAnchorKind = resource->anchorKind;
	}

	if (resource && !resource->motionInstanceIds.empty())
	{
		m_SelectedGroup = resource->objectId;
		m_PreviewAtCharacter = false;
		Select_State(resource->motionInstanceIds.front());
	}

	m_SelectedTrack = 0;
	m_SelectedKey = 0;
}

// 호출 위치 · CWorldObjectTool::Create_ResourceParent
// selected의 내용을 m_SelectedResources로 이동해 보관한다. 입력 id를 Select_Object에 전달한다.
void CWorldObjectTool::Select_ResourceRow(
	const string& id, const vector<string>& visibleRows, const bool control, const bool shift)
{
	if (Resource_Anchor(id).empty())
	{
		return;
	}

	auto selected = m_SelectedResources;
	auto anchor = m_ResourceSelectionAnchor;
	const auto first = std::find(visibleRows.begin(), visibleRows.end(), anchor);
	const auto last = std::find(visibleRows.begin(), visibleRows.end(), id);

	if (shift && first != visibleRows.end() && last != visibleRows.end())
	{
		if (!control)
		{
			selected.clear();
		}

		const auto begin = (std::min)(first, last), end = (std::max)(first, last);
		selected.insert(begin, end + 1);
	}
	else
	{
		if (!control)
		{
			selected.clear();
		}

		// 판단 1. control && selected.contains(id)에 따라 실행 대상이 갈린다. 이 조건이면 selected.erase 호출로 진행하고 반대쪽은
		// selected.insert 호출을 수행한다.
		if (control && selected.contains(id))
		{
			selected.erase(id);
		}
		else
		{
			selected.insert(id);
		}

		anchor = id;
	}

	if (const auto* folder = m_Document.Find_ObjectFolder(id))
	{
		Stop_Preview();
		m_SelectedObject.clear();
		m_SelectedGroup.clear();
		m_SelectedInstance.clear();
		m_SelectedFolder = id;
		m_ResourceAnchorKind = folder->anchorKind;
		m_SelectedBoxKind = BOX_KIND::NONE;
	}
	else
	{
		Select_Object(id);
	}

	m_SelectedResources = std::move(selected);
	m_ResourceSelectionAnchor = std::move(anchor);
}

// 입력 id를 m_Document.Find_ObjectFolder에 전달한다.
string CWorldObjectTool::Resource_Parent(const string& id) const
{
	if (const auto* folder = m_Document.Find_ObjectFolder(id))
	{
		return folder->parentId;
	}

	if (const auto* object = m_Document.Find_ObjectResource(id))
	{
		return object->parentId;
	}

	return {};
}

// 입력 id를 m_Document.Find_ObjectFolder에 전달한다.
string CWorldObjectTool::Resource_Anchor(const string& id) const
{
	if (const auto* folder = m_Document.Find_ObjectFolder(id))
	{
		return folder->anchorKind;
	}

	if (const auto* object = m_Document.Find_ObjectResource(id))
	{
		return object->anchorKind;
	}

	return {};
}

// m_Document.Find_ObjectFolder에 current를 인자로 전달한다.
string CWorldObjectTool::Resource_Label(const string& id) const
{
	// 판단 1. id에서 처리할 원소가 하나도 없을 때 반환할 값은 "Category root"이다. 이 경우 순회를 시작할 필요가 없다.
	if (id.empty())
	{
		return "Category root";
	}

	string label;
	auto current = id;

	for (size_t depth = 0; !current.empty() && depth <= 64u; ++depth)
	{
		string name;

		if (const auto* folder = m_Document.Find_ObjectFolder(current))
		{
			name = folder->displayName;
		}
		else if (const auto* object = m_Document.Find_ObjectResource(current))
		{
			name = object->displayName;
		}
		else
		{
			return id;
		}

		label = name + (label.empty() ? "" : " / " + label);
		current = Resource_Parent(current);
	}

	return label;
}

// parent를 키로 m_SelectedResources에서 존재 여부를 확인한다.
vector<string> CWorldObjectTool::Selected_ResourceRoots() const
{
	vector<string> roots;

	// 판단 1. roots에 넣을 값은 m_SelectedResources의 각 항목에서 가져온다.
	for (const auto& id : m_SelectedResources)
	{
		if (Resource_Anchor(id).empty())
		{
			continue;
		}

		auto parent = Resource_Parent(id);
		bool covered = false;

		for (size_t depth = 0; !parent.empty() && depth <= 64u; ++depth)
		{
			if (m_SelectedResources.contains(parent))
			{
				covered = true;
				break;
			}

			parent = Resource_Parent(parent);
		}

		if (!covered)
		{
			roots.push_back(id);
		}
	}

	return roots;
}

// ids가 비어 있는 경우 false를 반환한다.
bool CWorldObjectTool::Can_MoveResources(const vector<string>& ids, const string& parentId) const
{
	// 판단 1. ids에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (ids.empty())
	{
		return false;
	}

	const auto anchor = Resource_Anchor(ids.front());

	if (anchor.empty() || (!parentId.empty() && Resource_Anchor(parentId) != anchor))
	{
		return false;
	}

	// 판단 2. ids에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
	for (const auto& id : ids)
	{
		if (Resource_Anchor(id) != anchor)
		{
			return false;
		}

		auto parent = parentId;

		for (size_t depth = 0; !parent.empty(); ++depth)
		{
			if (parent == id || depth > 64u)
			{
				return false;
			}

			parent = Resource_Parent(parent);
		}
	}

	return true;
}

// Can_MoveResources에서 ids, parentId를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool CWorldObjectTool::Move_Resources(const vector<string>& ids, const string& parentId)
{
	// 판단 1. m_Document 갱신에 필요한 ids의 조건을 먼저 확인한다. !Can_MoveResources(ids, parentId)인 경우에는 false를 반환한다.
	if (!Can_MoveResources(ids, parentId))
	{
		m_Status = "Choose a parent in the same category, outside the selected branches. Existing objects preserved.";
		return false;
	}

	auto candidate = m_Document;

	for (const auto& id : ids)
	{
		if (auto* folder = candidate.Find_ObjectFolder(id))
		{
			folder->parentId = parentId;
		}
		else if (auto* object = candidate.Find_ObjectResource(id))
		{
			object->parentId = parentId;
		}
	}

	if (!candidate.Validate_ObjectHierarchy(m_Status))
	{
		return false;
	}

	m_Document = std::move(candidate);
	m_ResourceTreeView.valid = false;
	m_Document.Touch();
	m_Dirty = true;
	m_ObjectSearch[0] = 0;

	for (const auto& id : ids)
	{
		Reveal_Resource(id);
	}

	m_Status = "Moved " + std::to_string(ids.size()) + " selected branches to " + Resource_Label(parentId) +
			   ". Save to keep the hierarchy.";

	return true;
}

// candidate의 내용을 m_Document로 이동해 보관한다. Select_ResourceRow에 folder.folderId, false를 인자로 전달한다.
bool CWorldObjectTool::Create_ResourceParent(const vector<string>& ids)
{
	// 판단 1. ids에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!ids.empty() && !Can_MoveResources(ids, {}))
	{
		m_Status = "Select objects from one category to create a Parent. Existing objects preserved.";
		return false;
	}

	WORLD_SEQUENCE_OBJECT_FOLDER folder;
	folder.displayName = m_NewParentName.data();
	folder.anchorKind = ids.empty() ? m_ResourceAnchorKind : Resource_Anchor(ids.front());

	// 판단 2. ids에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!ids.empty())
	{
		folder.parentId = Resource_Parent(ids.front());

		for (const auto& id : ids)
		{
			if (Resource_Parent(id) != folder.parentId)
			{
				folder.parentId.clear();
				break;
			}
		}
	}

	for (uint32_t index = 1; index < UINT32_MAX; ++index)
	{
		folder.folderId = "world.object.folder." + std::to_string(index);

		if (!m_Document.Find_ObjectFolder(folder.folderId) && !m_Document.Find_ObjectResource(folder.folderId))
		{
			break;
		}
	}

	auto candidate = m_Document;
	candidate.Get_ObjectFolders().push_back(folder);

	for (const auto& id : ids)
	{
		if (auto* child = candidate.Find_ObjectFolder(id))
		{
			child->parentId = folder.folderId;
		}
		else if (auto* object = candidate.Find_ObjectResource(id))
		{
			object->parentId = folder.folderId;
		}
	}

	if (!candidate.Validate_ObjectHierarchy(m_Status))
	{
		return false;
	}

	m_Document = std::move(candidate);
	m_ResourceTreeView.valid = false;
	m_Document.Touch();
	m_Dirty = true;
	Select_ResourceRow(folder.folderId, {folder.folderId}, false, false);
	m_ObjectSearch[0] = 0;
	Reveal_Resource(folder.folderId);
	m_RevealResourceParents.insert(folder.folderId);
	m_Status = "Parent created with " + std::to_string(ids.size()) + " selected branches. Save to keep the hierarchy.";
	m_NewParentName[0] = 0;

	return true;
}

void CWorldObjectTool::Reveal_Resource(const string& id)
{
	// 판단 1. 리소스를 담은 상위 폴더들을 순서대로 열어 선택 대상이 편집기 트리에 보이게 한다.
	auto current = Resource_Parent(id);

	for (size_t depth = 0; !current.empty() && depth <= 64u; ++depth)
	{
		m_RevealResourceParents.insert(current);
		current = Resource_Parent(current);
	}
}

void CWorldObjectTool::Select_State(const string& id)
{
	m_NativeResourceSelected = false;

	if (const auto* group = Preview_Group())
	{
		const auto* instance = m_Document.Find_Instance(id);

		if (std::find(group->motionInstanceIds.begin(), group->motionInstanceIds.end(), id) ==
				group->motionInstanceIds.end() ||
			!instance || instance->bindings.size() != 1u ||
			!m_Document.Find_ObjectResource(instance->bindings.front().targetId))
		{
			m_Status = "The selected motion does not belong to this combined motion.";
			return;
		}

		// Editing another row must not stop, rewind or solo the combined preview.
		m_SelectedObject = instance->bindings.front().targetId;
		m_SelectedInstance = id;
		m_SelectedTrack = 0;
		m_SelectedKey = 0;
		m_SelectedEffectRow = 0;
		m_SelectedColliderRow = 0;
		m_SelectedBoxKind = BOX_KIND::NONE;
		return;
	}

	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
	const auto motions = resource ? StateIds(*resource) : vector<string>{};

	if (std::find(motions.begin(), motions.end(), id) == motions.end())
	{
		m_Status = "The selected motion does not belong to this object.";
		return;
	}

	Stop_Preview();
	m_SelectedInstance = id;
	m_SelectedTrack = 0;
	m_SelectedKey = 0;
	m_ClockMs = 0.f;

	// 판단 1. 원본 갈고리는 P33과 같은 저장된 Map 위치에서 시작한다. Play at Player의 명시적 선택은 유지한다.
	if (id == "world.sequence.instance.kouku.hook.original_preview")
	{
		m_PreviewAtCharacter = false;
	}

	m_SelectedColliderRow = 0;
	m_SelectedBoxKind = BOX_KIND::NONE;

	if (const auto* instance = m_Document.Find_Instance(id))
	{
		if (const auto* sequence = m_Document.Find_Template(instance->templateId))
		{
			m_GroupCount = static_cast<int>(sequence->objectMotion.EmissionCount());
		}
	}
}

// instance.bindings의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
vector<string> CWorldObjectTool::StateIds(const WORLD_SEQUENCE_OBJECT_RESOURCE& resource) const
{
	if (!resource.motionInstanceIds.empty())
	{
		return resource.motionInstanceIds;
	}

	if (!resource.sequenceInstanceId.empty())
	{
		return {resource.sequenceInstanceId};
	}

	vector<string> ids;

	// 판단 1. ids에 넣을 값은 m_Document.Get_Instances()의 각 항목에서 가져온다.
	for (const auto& instance : m_Document.Get_Instances())
	{
		if (std::any_of(
				instance.bindings.begin(),
				instance.bindings.end(),
				[&](const auto& binding)
				{
					return binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE &&
						   binding.targetId == resource.objectId;
				}))
		{
			ids.push_back(instance.instanceId);
		}
	}

	return ids;
}

// candidate의 내용을 m_Document로 이동해 보관한다. Select_Object에 resource.objectId를 인자로 전달한다.
bool CWorldObjectTool::Create_Object()
{
	if (!m_NewObjectName[0])
	{
		m_Status = "Enter an object name.";
		return false;
	}

	WORLD_SEQUENCE_OBJECT_RESOURCE resource;

	for (uint32_t index = 1; index < UINT32_MAX; ++index)
	{
		resource.objectId = "world.object.resource." + std::to_string(index);

		if (!m_Document.Find_ObjectResource(resource.objectId) && !m_Document.Find_ObjectFolder(resource.objectId))
		{
			break;
		}
	}

	resource.displayName = m_NewObjectName.data();
	resource.anchorKind = m_NewObjectAnchor == 2 ? "BOSS" : m_NewObjectAnchor == 1 ? "PLAYER" : "WORLD";
	resource.parentId = m_NewObjectParent;

	// 판단 1. push_back 호출에 필요한 resource의 조건을 먼저 확인한다. !resource.parentId.empty() &&
	// Resource_Anchor(resource.parentId) != resource.anchorKind인 경우에는 false를 반환한다.
	if (!resource.parentId.empty() && Resource_Anchor(resource.parentId) != resource.anchorKind)
	{
		m_Status = "The selected parent is no longer in this category. Existing objects preserved.";
		return false;
	}

	if (m_Document.Get_ObjectResources().size() >= CWorldSequenceDocument::MAX_INSTANCE_COUNT)
	{
		m_Status = "World object resource capacity reached.";
		return false;
	}

	auto candidate = m_Document;
	candidate.Get_ObjectResources().push_back(resource);

	if (!candidate.Validate_ObjectHierarchy(m_Status))
	{
		return false;
	}

	m_Document = std::move(candidate);
	Mark_Dirty();
	Select_Object(resource.objectId);
	m_ObjectSearch[0] = 0;
	Reveal_Resource(resource.objectId);
	m_Status =
		"Object created. Assign its shared model, then Create Motion in Object Detail. Assign Model before Save.";
	m_NewObjectName[0] = 0;
	m_NewStateName[0] = 0;

	return true;
}

// 선택한 오브젝트에 새 모션 템플릿과 인스턴스를 만들고 문서에 연결해 선택 상태로 전환한다. 실제 저장은 초안 저장 단계에서 진행한다.
void CWorldObjectTool::Create_State()
{
	auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);

	if (!resource || !m_SelectedInstance.empty() || !resource->sequenceInstanceId.empty() || !m_NewStateName[0])
	{
		return;
	}

	WORLD_SEQUENCE_TEMPLATE sequence;
	WORLD_SEQUENCE_INSTANCE instance;

	// 판단 1. push_back 호출에 필요한 resource의 조건을 먼저 확인한다. !Build_State(*resource, m_NewStateName.data(),
	// sequence, instance)인 경우에는 이 호출을 끝낸다.
	if (!Build_State(*resource, m_NewStateName.data(), sequence, instance))
	{
		return;
	}

	const bool firstMotion = StateIds(*resource).empty();

	m_Document.Get_Templates().push_back(std::move(sequence));
	m_Document.Get_Instances().push_back(instance);

	if (firstMotion)
	{
		resource->defaultMotionInstanceId = instance.instanceId;
	}

	Mark_Dirty();
	Select_State(instance.instanceId);
	m_PristinePatternId = instance.instanceId;
	m_NewStateName[0] = 0;
	m_Status = "Motion created. Append Clip or edit Transform/Physics, then Save.";
}

// sequence.displayName에 stateName 값을 기록한다. instance.anchorKind가 "WORLD"인 분기에서는 level에 CLevel_KoukuSaydonArena::Get_Active()를 기록한다.
bool CWorldObjectTool::Build_State(
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource,
	const string& stateName,
	WORLD_SEQUENCE_TEMPLATE& sequence,
	WORLD_SEQUENCE_INSTANCE& instance)
{
	if (m_Document.Get_Templates().size() >= CWorldSequenceDocument::MAX_TEMPLATE_COUNT ||
		m_Document.Get_Instances().size() >= CWorldSequenceDocument::MAX_INSTANCE_COUNT)
	{
		m_Status = "World sequence document capacity reached.";
		return false;
	}

	for (uint32_t index = 1; index < UINT32_MAX; ++index)
	{
		sequence.sequenceId = resource.objectId + ".state." + std::to_string(index);
		instance.instanceId = sequence.sequenceId + ".instance";

		if (!m_Document.Find_Template(sequence.sequenceId) && !m_Document.Find_Instance(instance.instanceId))
		{
			break;
		}
	}

	sequence.displayName = stateName;
	sequence.durationMs = 2000;
	WORLD_SEQUENCE_TRACK track;
	track.slotId = "object";
	track.keys.push_back({});
	WORLD_SEQUENCE_TRANSFORM_KEY end;
	end.timeMs = sequence.durationMs;
	track.keys.push_back(end);
	sequence.tracks.push_back(track);
	instance.templateId = sequence.sequenceId;
	instance.anchorKind = resource.anchorKind;
	instance.bindings.push_back({"object", WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE, resource.objectId});

	if (instance.anchorKind == "WORLD")
	{
		auto* level = CLevel_KoukuSaydonArena::Get_Active();

		// 판단 1. level의 멤버 Try_Get_AuthoringPreviewPlacement에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!level)
		{
			m_Status = "Map state creation requires the active KoukuSaydon arena.";
			return false;
		}

		if (!level->Try_Get_AuthoringPreviewPlacement(instance.position, m_Status))
		{
			m_Status = "Map state needs the current character placement: " + m_Status;
			return false;
		}
	}

	return true;
}

// resource.anchorKind 값이 anchorKind와 같은 경우 또는 resource.sequenceInstanceId가 비어 있지 않은 경우 이 단계에서 반환한다. resource.anchorKind에 anchorKind 값을 기록한다. anchorKind가 "WORLD"인 분기에서는 level에 CLevel_KoukuSaydonArena::Get_Active()를 기록한다.
void CWorldObjectTool::Change_ResourceAnchor(WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const string& anchorKind)
{
	if (resource.anchorKind == anchorKind || !resource.sequenceInstanceId.empty())
	{
		return;
	}

	if (!resource.parentId.empty() ||
		std::any_of(
			m_Document.Get_ObjectFolders().begin(),
			m_Document.Get_ObjectFolders().end(),
			[&](const auto& child)
			{
				return child.parentId == resource.objectId;
			}) ||
		std::any_of(
			m_Document.Get_ObjectResources().begin(),
			m_Document.Get_ObjectResources().end(),
			[&](const auto& child)
			{
				return child.parentId == resource.objectId;
			}))
	{
		m_Status =
			"Move this Object and its children to Category root before changing its Anchor Type. Existing hierarchy preserved.";
		return;
	}

	if (anchorKind != "WORLD")
	{
		for (const auto& id : StateIds(resource))
		{
			if (const auto* instance = m_Document.Find_Instance(id))
			{
				if (const auto* sequence = m_Document.Find_Template(instance->templateId);
					sequence && !sequence->colliderTracks.empty())
				{
					m_Status = "Collider Motions require a Map anchor. Existing Object and Collider rows preserved.";
					return;
				}
			}
		}
	}

	float3_t position{};

	if (anchorKind == "WORLD")
	{
		auto* level = CLevel_KoukuSaydonArena::Get_Active();

		if (!level || !level->Try_Get_AuthoringPreviewPlacement(position, m_Status))
		{
			m_Status = "Map anchor needs the current character placement: " + m_Status;
			return;
		}
	}

	resource.anchorKind = anchorKind;

	if (anchorKind != "BOSS")
	{
		resource.anchorBossArchetypeId.clear();
		resource.anchorBone.clear();
	}

	for (const auto& id : StateIds(resource))
	{
		auto* instance = m_Document.Find_Instance(id);

		// 판단 1. instance의 멤버 anchorKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!instance || instance->anchorKind == anchorKind)
		{
			continue;
		}

		instance->anchorKind = anchorKind;
		instance->position = position;
	}

	Mark_Dirty();
	m_Status = anchorKind == "BOSS"
				   ? "Boss anchor applied to this resource's states. Choose the boss and BODY bone below."
			   : anchorKind == "PLAYER"
				   ? "Character anchor applied to this resource's states; offsets start at the character origin."
				   : "Map anchor applied to this resource's states at the current character position.";
}

// “Show All” 조작을 받으면 m_DetailOpen를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CWorldObjectTool::Render_WindowMenu()
{
	if (!ImGui::BeginMenuBar())
	{
		return;
	}

	if (ImGui::BeginMenu("Windows"))
	{
		ImGui::MenuItem("Object Resources", nullptr, &m_ResourcesOpen);
		ImGui::MenuItem("Object Sequencer", nullptr, &m_SequencerOpen);
		ImGui::MenuItem("Object Detail", nullptr, &m_DetailOpen);
		ImGui::Separator();

		// 판단 1. ‘Show All’에 선택 입력이 들어온 프레임에만 m_ResourcesOpen에 m_SequencerOpen = m_DetailOpen = true 값을
		// 저장한다.
		if (ImGui::MenuItem("Show All"))
		{
			m_ResourcesOpen = m_SequencerOpen = m_DetailOpen = true;
		}

		if (ImGui::MenuItem("Reset Window Layout"))
		{
			m_ResourcesOpen = m_SequencerOpen = m_DetailOpen = true;
			m_ResetLayoutRequested = true;
		}

		if (ImGui::MenuItem("Close World Object Tool"))
		{
			m_Open = false;
		}

		ImGui::EndMenu();
	}

	ImGui::EndMenuBar();
}

// 화면의 “Discard and Reload” 항목의 입력 분기에서 Load_Source를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_Toolbar()
{
	if (ImGui::Button("Reload Source"))
	{
		if (m_Dirty)
		{
			ImGui::OpenPopup("Reload object source?");
		}
		else
		{
			Load_Source();
		}
	}

	if (ImGui::BeginPopupModal("Reload object source?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("Reload discards this tool's unsaved object/state edits.");

		// 판단 1. ‘Discard and Reload’에 선택 입력이 들어온 프레임에만 Load_Source을 호출한다.
		if (ImGui::Button("Discard and Reload"))
		{
			Load_Source();
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Keep Editing"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_Ready || m_PublishProcess);

	if (ImGui::Button("Save"))
	{
		Save_Source(false);
	}

	ImGui::SameLine();
	Render_PublishButton();
	ImGui::EndDisabled();
	ImGui::SameLine();
	Render_HistoryControls("ObjectToolbarHistory");

	if (m_CompositionPreviewPlacement)
	{
		const auto& position = m_CompositionPreviewPlacement->position;
		ImGui::TextWrapped(
			"World box preview: %.3f, %.3f, %.3f. Position, rotation and scale come from the selected box.",
			position.x,
			position.y,
			position.z);

		if (ImGui::Button("Use saved Motion position"))
		{
			m_CompositionPreviewPlacement.reset();
			m_CompositionPreviewObjectId.clear();
			m_PreviewAtCharacter = false;
			m_PreviewDirty = m_PreviewActive;
		}
	}

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}
}

// Resource 표시만 갱신한다. 저작 변경은 Touch/Load/Save에서 무효화하며,
// 동일 revision 재로드와 선택·Preview 변경을 저장 세대/표시 상태로 구분한다.
// 후보는 값으로 완성한 뒤 교체하므로 source vector의 재배치나 Undo 뒤 포인터를 빌리지 않는다.
void CWorldObjectTool::Refresh_ResourceTreeView(const string& search)
{
	if (m_ResourceTreeView.valid && m_ResourceTreeView.revision == m_Document.Get_Revision() &&
		m_ResourceTreeView.savedGeneration == m_SavedGeneration && m_ResourceTreeView.search == search)
	{
		return;
	}

	RESOURCE_TREE_VIEW staged;
	staged.revision = m_Document.Get_Revision();
	staged.savedGeneration = m_SavedGeneration;
	staged.search = search;

	const auto stateMatches = [&search](const string& id, const WORLD_SEQUENCE_TEMPLATE* sequence)
	{
		const auto searchable = sequence ? sequence->displayName + " " + sequence->sequenceId + " " + id : id;

		return Lower(searchable).find(search) != string::npos;
	};
	const auto addRow = [&](const string& id, const string& parent, const string& anchor, bool matches)
	{
		staged.children[parent.empty() ? "category:" + anchor : parent].push_back(id);

		if (!matches)
		{
			return;
		}

		staged.directMatches.insert(id);

		auto current = id;

		for (size_t depth = 0; !current.empty() && depth <= 64u; ++depth)
		{
			staged.matchingBranches.insert(current);
			current = Resource_Parent(current);
		}
	};

	for (const auto& folder : m_Document.Get_ObjectFolders())
	{
		addRow(
			folder.folderId,
			folder.parentId,
			folder.anchorKind,
			search.empty() || Lower(folder.displayName + " " + folder.folderId).find(search) != string::npos);
	}

	// 판단 1. m_Document.Get_ObjectResources()에는 개별 적용 대상이 들어 있다. emplace 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& resource : m_Document.Get_ObjectResources())
	{
		auto states = StateIds(resource);
		bool matches =
			search.empty() || Lower(resource.displayName + " " + resource.objectId).find(search) != string::npos;

		if (!matches)
		{
			for (const auto& id : states)
			{
				const auto* state = m_Document.Find_Instance(id);

				if (stateMatches(id, state ? m_Document.Find_Template(state->templateId) : nullptr))
				{
					matches = true;
					break;
				}
			}
		}

		addRow(resource.objectId, resource.parentId, resource.anchorKind, matches);
		staged.states.emplace(resource.objectId, std::move(states));

		if (resource.anchorKind == "WORLD")
		{
			++staged.counts[0];
		}
		else if (resource.anchorKind == "PLAYER")
		{
			++staged.counts[1];
		}
		else if (resource.anchorKind == "BOSS")
		{
			++staged.counts[2];
		}
	}

	staged.valid = true;
	m_ResourceTreeView = std::move(staged);
}

// 호출 위치 · CWorldObjectTool::Render_ContentPane
void CWorldObjectTool::Render_Resources(const bool fillPane)
{
	// 판단 1. 통합 Object 목록에는 Toolbar가 없으므로 Parent 편집의 저장과 상태를 여기서도 제공한다.
	// Save는 문서를 교체하므로 이번 프레임의 목록 참조를 만들기 전에 반환한다.
	if (Render_SaveButton())
	{
		return;
	}

	ImGui::SameLine();
	ImGui::TextDisabled("%s", m_Dirty ? "Data: unsaved local changes" : "Data: saved");

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered() && !m_Status.empty())
	{
		ImGui::SetTooltip("%s", m_Status.c_str());
	}

	bool createParent = false, moveParent = false;

	// 판단 3. ‘Create Object’에 선택 입력이 들어온 프레임에만 m_CreateObjectFailed에 false 값을 저장한다.
	if (ImGui::Button("Create Object"))
	{
		m_CreateObjectFailed = false;
		m_NewObjectParent = m_SelectedResources.size() == 1u ? *m_SelectedResources.begin() : string{};

		const auto anchor = m_NewObjectParent.empty() ? m_ResourceAnchorKind : Resource_Anchor(m_NewObjectParent);

		m_NewObjectAnchor = anchor == "BOSS" ? 2 : anchor == "PLAYER" ? 1 : 0;
		ImGui::OpenPopup("Create Object Resource");
	}

	ImGui::SameLine();
	ImGui::TextDisabled(
		"%zu resources / %zu selected",
		m_Document.Get_ObjectResources().size(),
		m_SelectedResources.size());

	if (ImGui::Button("Create Parent"))
	{
		createParent = true;
	}

	ImGui::BeginDisabled(m_SelectedResources.empty());

	if (ImGui::Button("Move to Parent"))
	{
		moveParent = true;
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled("Ctrl: toggle selection | Shift: select row range");
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##ObjectSearch",
		"Search object, parent or motion",
		m_ObjectSearch.data(),
		m_ObjectSearch.size());

	const float treeHeight = (std::max)(120.f, ImGui::GetContentRegionAvail().y * (fillPane ? 1.f : .28f));
	vector<string> visibleRows;
	string clicked, contextRow, contextMotion, contextMotionObject;
	bool control = false, shift = false;

	if (ImGui::BeginChild("ObjectResourceTree", ImVec2(0.f, treeHeight), true))
	{
		const auto search = Lower(m_ObjectSearch.data());
		const auto stateMatches = [&search](const string& id, const WORLD_SEQUENCE_TEMPLATE* sequence)
		{
			const auto searchable = sequence ? sequence->displayName + " " + sequence->sequenceId + " " + id : id;

			return Lower(searchable).find(search) != string::npos;
		};

		Refresh_ResourceTreeView(search);

		const auto& children = m_ResourceTreeView.children;
		const auto& directMatches = m_ResourceTreeView.directMatches;
		const auto& matchingBranches = m_ResourceTreeView.matchingBranches;
		const vector<string> emptyStates;
		const auto rowInput = [&](const string& id)
		{
			visibleRows.push_back(id);

			if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
			{
				clicked = id;
				control = ImGui::GetIO().KeyCtrl;
				shift = ImGui::GetIO().KeyShift;
			}

			if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
			{
				contextRow = id;
			}

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", id.c_str());
			}
		};
		function<void(const string&, bool)> renderBranch;
		renderBranch = [&](const string& id, const bool parentMatches)
		{
			if (!parentMatches && !matchingBranches.contains(id))
			{
				return;
			}

			const auto* folder = m_Document.Find_ObjectFolder(id);
			const auto* resource = m_Document.Find_ObjectResource(id);

			if (!folder && !resource)
			{
				return;
			}

			const bool matches = parentMatches || directMatches.contains(id);
			const bool combined = resource && !resource->motionInstanceIds.empty();
			const auto stateRows = m_ResourceTreeView.states.find(id);
			const auto& states = stateRows != m_ResourceTreeView.states.end() ? stateRows->second : emptyStates;
			const auto descendants = children.find(id);
			const bool hasChildren = descendants != children.end() && !descendants->second.empty();
			const bool leaf = !hasChildren && (folder || combined || states.empty());
			const string label = folder ? folder->displayName + " [Parent]"
										: resource->displayName + (resource->sequenceInstanceId.empty() &&
																		   resource->modelAssetId.empty() && !combined
																	   ? " [assign model]"
																	   : "");

			ImGui::PushID(id.c_str());
			ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
									   ImGuiTreeNodeFlags_SpanAvailWidth;

			if (m_SelectedResources.contains(id))
			{
				flags |= ImGuiTreeNodeFlags_Selected;
			}

			if (leaf)
			{
				flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
			}

			if (!search.empty() || m_RevealResourceParents.erase(id))
			{
				ImGui::SetNextItemOpen(true, ImGuiCond_Always);
			}

			const bool open = ImGui::TreeNodeEx("Resource", flags, "%s", label.c_str());

			rowInput(id);

			if (resource && !resource->modelAssetId.empty() && !combined && resource->sequenceInstanceId.empty())
			{
				Offer_CompositionResourceDrag(
					label.c_str(),
					[&, id]()
					{
						return Capture_CompositionObject(id, {}, m_Status);
					});
			}

			if (open && !leaf)
			{
				if (resource && !combined)
				{
					for (const auto& motionId : states)
					{
						const auto* instance = m_Document.Find_Instance(motionId);
						const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

						if (!matches && !stateMatches(motionId, sequence))
						{
							continue;
						}

						ImGui::PushID(motionId.c_str());

						if (ImGui::Selectable(
								sequence ? sequence->displayName.c_str() : motionId.c_str(),
								motionId == m_SelectedInstance))
						{
							Select_Object(id);
							m_SelectedGroup.clear();
							Select_State(motionId);
						}

						if (ImGui::IsItemHovered())
						{
							ImGui::SetTooltip("Motion: %s", motionId.c_str());
						}

						if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
						{
							contextMotion = motionId;
							contextMotionObject = id;
						}

						Offer_CompositionResourceDrag(
							sequence ? sequence->displayName.c_str() : motionId.c_str(),
							[&, id, motionId]()
							{
								return Capture_CompositionObject(id, motionId, m_Status);
							});
						ImGui::PopID();
					}
				}

				if (hasChildren)
				{
					for (const auto& child : descendants->second)
					{
						renderBranch(child, matches);
					}
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		};

		for (const char* anchor : {"WORLD", "PLAYER", "BOSS"})
		{
			const char* category = anchor[0] == 'W' ? "Map" : anchor[0] == 'B' ? "Boss" : "Character";
			const size_t count = m_ResourceTreeView.counts[anchor[0] == 'W' ? 0u : anchor[0] == 'P' ? 1u : 2u];

			if (!m_RevealResourceParents.empty())
			{
				ImGui::SetNextItemOpen(true, ImGuiCond_Always);
			}

			const bool open = ImGui::TreeNodeEx(
				anchor,
				ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick,
				"%s (%zu)",
				category,
				count);

			// 판단 4. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Select_Object을 호출한다.
			if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
			{
				Select_Object({});
				m_ResourceAnchorKind = anchor;
			}

			if (open)
			{
				if (const auto found = children.find(string("category:") + anchor); found != children.end())
				{
					for (const auto& id : found->second)
					{
						renderBranch(id, search.empty());
					}
				}

				ImGui::TreePop();
			}
		}
	}

	ImGui::EndChild();

	// Resolve after drawing so Shift also sees rows below the click in this frame.
	if (!clicked.empty())
	{
		Select_ResourceRow(clicked, visibleRows, control, shift);

		if (!control && !shift && Preview_Group())
		{
			m_SequencerOpen = true;
			m_DetailOpen = true;
			Seek(0.f);
		}
	}

	if (!contextRow.empty())
	{
		if (!m_SelectedResources.contains(contextRow))
		{
			Select_ResourceRow(contextRow, visibleRows, false, false);
		}
		else if (m_SelectedResources.size() == 1u && !m_SelectedInstance.empty())
		{
			Select_Object(contextRow);
		}

		ImGui::OpenPopup("Object Resource Context");
	}

	if (ImGui::BeginPopup("Object Resource Context"))
	{
		if (ImGui::MenuItem("Create Parent"))
		{
			createParent = true;
		}

		if (ImGui::MenuItem("Move to Parent", nullptr, false, !m_SelectedResources.empty()))
		{
			moveParent = true;
		}

		ImGui::Separator();

		const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
		const bool copyable = m_SelectedResources.size() == 1u && resource && !resource->modelAssetId.empty() &&
							  resource->sequenceInstanceId.empty() && resource->motionInstanceIds.empty();

		if (ImGui::MenuItem("Copy Object", "Ctrl+C", false, copyable))
		{
			m_PendingCompositionEdit = COMPOSITION_EDIT_COMMAND::COPY;
		}

		if (ImGui::MenuItem(
				"Paste",
				"Ctrl+V",
				false,
				bool(CCompositionClipboard::Get().Read()) && m_SelectedResources.size() <= 1u))
		{
			m_PendingCompositionEdit = COMPOSITION_EDIT_COMMAND::PASTE;
		}

		if (ImGui::MenuItem("Duplicate Object", "Ctrl+D", false, copyable))
		{
			m_PendingCompositionEdit = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
		}

		ImGui::EndPopup();
	}

	if (!contextMotion.empty())
	{
		Select_Object(contextMotionObject);
		Select_State(contextMotion);
		ImGui::OpenPopup("Object Motion Context");
	}

	if (ImGui::BeginPopup("Object Motion Context"))
	{
		if (ImGui::MenuItem("Copy Motion", "Ctrl+C"))
		{
			m_PendingCompositionEdit = COMPOSITION_EDIT_COMMAND::COPY;
		}

		if (ImGui::MenuItem("Paste", "Ctrl+V", false, bool(CCompositionClipboard::Get().Read())))
		{
			m_PendingCompositionEdit = COMPOSITION_EDIT_COMMAND::PASTE;
		}

		if (ImGui::MenuItem("Duplicate Motion", "Ctrl+D"))
		{
			m_PendingCompositionEdit = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
		}

		ImGui::EndPopup();
	}

	if (createParent || moveParent)
	{
		m_ParentEditSelection = Selected_ResourceRoots();
		m_MoveResourceParent.clear();
		m_NewParentName[0] = 0;
		ImGui::OpenPopup(createParent ? "Create Resource Parent" : "Move Resources to Parent");
	}

	if (ImGui::BeginPopupModal("Create Object Resource", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::InputTextWithHint("Name", "New object name", m_NewObjectName.data(), m_NewObjectName.size());
		ImGui::TextWrapped("Parent: %s", Resource_Label(m_NewObjectParent).c_str());
		ImGui::BeginDisabled(!m_NewObjectParent.empty());
		ImGui::Combo("Anchor Type", &m_NewObjectAnchor, "Map\0Character\0Boss\0");
		ImGui::EndDisabled();
		ImGui::TextUnformatted("Assign a model, then add Motions in Object Detail.");
		ImGui::BeginDisabled(!m_NewObjectName[0]);

		if (ImGui::Button("Create"))
		{
			m_CreateObjectFailed = !Create_Object();

			if (!m_CreateObjectFailed)
			{
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		if (m_CreateObjectFailed)
		{
			ImGui::TextWrapped("%s", m_Status.c_str());
		}

		ImGui::EndPopup();
	}

	if (ImGui::BeginPopupModal("Create Resource Parent", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::Text("Group %zu selected branches", m_ParentEditSelection.size());
		ImGui::InputTextWithHint("Parent Name", "New parent name", m_NewParentName.data(), m_NewParentName.size());
		ImGui::BeginDisabled(!m_NewParentName[0]);

		if (ImGui::Button("Create"))
		{
			if (Create_ResourceParent(m_ParentEditSelection))
			{
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		if (!m_Status.empty())
		{
			ImGui::TextWrapped("%s", m_Status.c_str());
		}

		ImGui::EndPopup();
	}

	if (ImGui::BeginPopupModal("Move Resources to Parent", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::Text("Move %zu selected branches", m_ParentEditSelection.size());
		ImGui::SetNextItemWidth(420.f);

		if (ImGui::BeginCombo("Parent", Resource_Label(m_MoveResourceParent).c_str()))
		{
			if (ImGui::Selectable("Category root", m_MoveResourceParent.empty()))
			{
				m_MoveResourceParent.clear();
			}

			const auto target = [&](const string& id)
			{
				if (!Can_MoveResources(m_ParentEditSelection, id))
				{
					return;
				}

				ImGui::PushID(id.c_str());

				if (ImGui::Selectable(Resource_Label(id).c_str(), m_MoveResourceParent == id))
				{
					m_MoveResourceParent = id;
				}

				ImGui::PopID();
			};

			for (const auto& folder : m_Document.Get_ObjectFolders())
			{
				target(folder.folderId);
			}

			for (const auto& object : m_Document.Get_ObjectResources())
			{
				target(object.objectId);
			}

			ImGui::EndCombo();
		}

		ImGui::TextUnformatted("Object models, positions, counts and Motions stay unchanged.");
		ImGui::BeginDisabled(!Can_MoveResources(m_ParentEditSelection, m_MoveResourceParent));

		if (ImGui::Button("Move"))
		{
			if (Move_Resources(m_ParentEditSelection, m_MoveResourceParent))
			{
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		if (!m_Status.empty())
		{
			ImGui::TextWrapped("%s", m_Status.c_str());
		}

		ImGui::EndPopup();
	}
}

// modelAssetId가 비어 있는 경우 이 단계에서 반환한다. staged의 내용을 m_AnimationResources로 이동해 보관한다. CRuntimeAssetRoot::Resolve에 modelAssetId를 인자로 전달한다.
void CWorldObjectTool::Refresh_AnimationResources()
{
	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
	const string modelAssetId = !resource || !resource->sequenceInstanceId.empty()
									? ""
									: (m_SelectedInstance.empty() && m_AnimationCandidateObjectId == m_SelectedObject &&
											   !m_AnimationCandidateModelAssetId.empty()
										   ? m_AnimationCandidateModelAssetId
										   : resource->modelAssetId);

	if (m_AnimationObjectId != m_SelectedObject || m_AnimationModelAssetId != modelAssetId)
	{
		m_AnimationResources.clear();
		m_SelectedAnimationClip.clear();
	}

	m_AnimationObjectId = m_SelectedObject;
	m_AnimationModelAssetId = modelAssetId;
	m_AnimationCatalogReady = false;

	// 판단 1. resource의 멤버 sequenceInstanceId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!resource)
	{
		m_AnimationResourceStatus = "Select or Create Object first.";
		return;
	}

	if (!resource->sequenceInstanceId.empty())
	{
		m_AnimationResourceStatus =
			"This placed object uses its existing sequence tracks; it has no separate native clip catalog.";
		return;
	}

	if (modelAssetId.empty())
	{
		m_AnimationResourceStatus = "Select a WModel in Physical Resources to list its native animations.";
		return;
	}

	const auto path = CRuntimeAssetRoot::Resolve(modelAssetId);
	vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> catalog;
	string status;

	if (path.empty() || !Engine::CWModelDecoder::Read_AnimationCatalog(path, catalog, status))
	{
		m_AnimationResourceStatus = "Animation catalog unavailable: " + modelAssetId + ": " +
									(path.empty() ? "invalid Resources-relative path" : status) +
									". Existing object and patterns are unchanged.";
		return;
	}

	vector<ANIMATION_RESOURCE> staged;

	// 판단 2. staged에 넣을 값은 catalog의 각 항목에서 가져온다.
	for (const auto& clip : catalog)
	{
		// Match the CAnimation clock used by WorldSequenceObject::Sample.
		const double duration = static_cast<double>(clip.durationTicks) / Engine::CAnimation::COOKED_TICK_RATE * 1000.;

		if (clip.name.empty() || !std::isfinite(duration) || duration <= 0.)
		{
			m_AnimationResourceStatus =
				"Invalid animation timing: " + modelAssetId + ". Existing patterns are unchanged.";
			return;
		}

		staged.push_back({clip.name, duration});
	}

	m_AnimationResources = std::move(staged);
	m_AnimationCatalogReady = true;

	if (std::none_of(
			m_AnimationResources.begin(),
			m_AnimationResources.end(),
			[&](const auto& clip)
			{
				return clip.clipName == m_SelectedAnimationClip;
			}))
	{
		m_SelectedAnimationClip.clear();
	}

	m_AnimationResourceStatus =
		m_AnimationResources.empty()
			? "This model has no native animation. Assign Model on the parent Object, then author Transform keys or Physics on a child Motion."
			: std::to_string(m_AnimationResources.size()) +
				  " native clips. Select one and Append Clip to the selected Motion.";
}

// 화면의 “Refresh Animations” 항목의 입력 분기에서 Refresh_AnimationResources를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_AnimationResources()
{
	ImGui::SeparatorText("Animation Resources");

	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
	const string modelAssetId = !resource || !resource->sequenceInstanceId.empty()
									? ""
									: (m_SelectedInstance.empty() && m_AnimationCandidateObjectId == m_SelectedObject &&
											   !m_AnimationCandidateModelAssetId.empty()
										   ? m_AnimationCandidateModelAssetId
										   : resource->modelAssetId);

	if (m_AnimationObjectId != m_SelectedObject || m_AnimationModelAssetId != modelAssetId)
	{
		Refresh_AnimationResources();
	}

	if (!resource || !resource->sequenceInstanceId.empty())
	{
		ImGui::TextWrapped("%s", m_AnimationResourceStatus.c_str());
		return;
	}

	// 판단 1. ‘Refresh Animations’에 선택 입력이 들어온 프레임에만 Refresh_AnimationResources을 호출한다.
	if (ImGui::Button("Refresh Animations"))
	{
		Refresh_AnimationResources();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_SelectedInstance.empty() || !m_AnimationCatalogReady || m_AnimationModelAssetId.empty());

	if (ImGui::Button("Assign Model"))
	{
		Assign_SelectedModel();
		resource = m_Document.Find_ObjectResource(m_SelectedObject);
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped("%s", m_AnimationResourceStatus.c_str());

	if (!modelAssetId.empty())
	{
		ImGui::TextWrapped("Model: %s", modelAssetId.c_str());
	}

	const auto* instance = m_Document.Find_Instance(m_SelectedInstance);
	const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	if (sequence)
	{
		ImGui::TextWrapped("Selected Motion: %s", sequence->displayName.c_str());
	}
	else
	{
		ImGui::TextWrapped(
			"Select a child Motion to append clips. Shared model assignment belongs to the parent Object.");
	}

	ImGui::BeginDisabled(!m_AnimationCatalogReady || m_SelectedAnimationClip.empty() || !sequence);

	if (ImGui::Button("Append Clip"))
	{
		Append_SelectedAnimation();
	}

	ImGui::EndDisabled();
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##AnimationSearch",
		"Search native animation",
		m_AnimationSearch.data(),
		m_AnimationSearch.size());

	const auto search = Lower(m_AnimationSearch.data());
	const float height = (std::max)(100.f, ImGui::GetContentRegionAvail().y);

	if (ImGui::BeginChild("NativeAnimationCatalog", ImVec2(0.f, height), true))
	{
		for (const auto& clip : m_AnimationResources)
		{
			if (!search.empty() && Lower(clip.clipName).find(search) == string::npos)
			{
				continue;
			}

			ImGui::PushID(clip.clipName.c_str());

			const float nameWidth = (std::max)(80.f, ImGui::GetContentRegionAvail().x - 82.f);

			if (ImGui::Selectable(
					clip.clipName.c_str(),
					clip.clipName == m_SelectedAnimationClip,
					0,
					ImVec2(nameWidth, 0.f)))
			{
				m_SelectedAnimationClip = clip.clipName;
				m_NativeResourceSelected = true;
				m_SelectedBoxKind = BOX_KIND::NONE;
			}

			Offer_CompositionResourceDrag(
				clip.clipName.c_str(),
				[&]() -> COMPOSITION_TRANSFER
				{
					auto transfer = std::make_shared<COMPOSITION_ANIMATION_TRANSFER>();
					transfer->label = clip.clipName;
					transfer->resource.strModelAssetId = m_AnimationModelAssetId;
					transfer->resource.strSourceAssetId = m_AnimationModelAssetId;
					transfer->resource.strRuntimeClip = clip.clipName;
					transfer->resource.strDisplayName = clip.clipName;
					transfer->resource.iDurationMs =
						static_cast<uint32_t>((std::clamp)(std::ceil(clip.durationMs), 1., 600000.));
					return transfer;
				});

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"%s\n%.3f ms\n%s",
					clip.clipName.c_str(),
					clip.durationMs,
					m_AnimationModelAssetId.c_str());
			}

			ImGui::SameLine();
			ImGui::TextDisabled("%.0f ms", clip.durationMs);
			ImGui::PopID();
		}
	}

	ImGui::EndChild();
}

// 화면의 “Play Effect” 항목의 입력 분기에서 Play_SelectedEffect를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_EffectResources()
{
	if (!ImGui::CollapsingHeader("Effects", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	const bool reload = ImGui::Button("Reload Effects");

	if (!m_EffectInventoryLoaded || reload)
	{
		vector<EFFECT_V2_RESOURCE_SUMMARY> staged;

		if (CEffectV2Catalog::Get().Read_Inventory(staged, m_EffectResourceStatus))
		{
			m_EffectResources = std::move(staged);
		}

		vector<CEffectAuthoringResourceTree::RESOURCE> authored, organization;
		string authoredStatus, organizationStatus;

		if (CEffectAuthoringResourceTree::Read_V1Inventory(authored, authoredStatus))
		{
			if (CEffectAuthoringResourceTree::Read_V1Organization(organization, organizationStatus))
			{
				for (auto& row : authored)
				{
					if (const auto found = std::find_if(
							organization.begin(),
							organization.end(),
							[&](const auto& value)
							{
								return value.strAssetId == row.strAssetId;
							});
						found != organization.end())
					{
						row.strDisplayName = found->strDisplayName;
						row.CategoryPath = found->CategoryPath;
					}
				}
			}

			m_AuthoredEffectResources = std::move(authored);
		}

		for (const auto& status : {authoredStatus, organizationStatus})
		{
			if (!status.empty())
			{
				m_EffectResourceStatus += (m_EffectResourceStatus.empty() ? "" : "\n") + status;
			}
		}

		m_EffectInventoryLoaded = true;
	}

	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##ObjectEffectSearch",
		"Search fire / flame / doll / effect",
		m_EffectSearch.data(),
		m_EffectSearch.size());

	const auto search = Lower(m_EffectSearch.data());

	if (ImGui::BeginChild("ObjectEffects", ImVec2(0.f, 180.f), true))
	{
		ImGui::PushID("Authored");

		// 판단 1. transfer->items에 넣을 값은 m_AuthoredEffectResources의 각 항목에서 가져온다.
		for (const auto& effect : m_AuthoredEffectResources)
		{
			if (!search.empty() && Lower(effect.strDisplayName + " " + effect.strAssetId).find(search) == string::npos)
			{
				continue;
			}

			ImGui::PushID(effect.strAssetId.c_str());

			const auto& label = effect.strDisplayName.empty() ? effect.strAssetId : effect.strDisplayName;
			ImGui::BeginDisabled(!effect.strStatus.empty());

			if (ImGui::Selectable(
					label.c_str(),
					m_SelectedEffectAuthored && m_SelectedEffectResource == effect.strAssetId))
			{
				m_SelectedEffectResource = effect.strAssetId;
				m_SelectedEffectAuthored = m_NativeResourceSelected = true;
				m_SelectedBoxKind = BOX_KIND::NONE;
			}

			Offer_CompositionResourceDrag(
				label.c_str(),
				[&]() -> COMPOSITION_TRANSFER
				{
					if (!effect.strStatus.empty())
					{
						return {};
					}

					auto transfer = std::make_shared<COMPOSITION_EFFECT_TRANSFER>();
					transfer->label = label;
					COMPOSITION_EFFECT_ITEM item;
					item.resourceId = effect.strAssetId;
					item.displayName = label;
					transfer->items.push_back(std::move(item));
					return transfer;
				});
			ImGui::EndDisabled();

			// 판단 1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip("%s\n%s", effect.strAssetId.c_str(), effect.strStatus.c_str());
			}

			ImGui::PopID();
		}

		ImGui::PopID();
		ImGui::PushID("Typed");

		for (const auto& effect : m_EffectResources)
		{
			if (!search.empty() &&
				Lower(effect.strDisplayName + " " + effect.strResourceId).find(search) == string::npos)
			{
				continue;
			}

			ImGui::PushID(effect.strResourceId.c_str());

			const auto label = string(effect.eKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "[Group] " : "[Leaf] ") +
							   (effect.strDisplayName.empty() ? effect.strResourceId : effect.strDisplayName);

			ImGui::BeginDisabled(!effect.strStatus.empty());

			if (ImGui::Selectable(
					label.c_str(),
					!m_SelectedEffectAuthored && m_SelectedEffectResource == effect.strResourceId &&
						m_SelectedEffectKind == effect.eKind))
			{
				m_SelectedEffectResource = effect.strResourceId;
				m_SelectedEffectKind = effect.eKind;
				m_SelectedEffectAuthored = false;
				m_NativeResourceSelected = true;
				m_SelectedBoxKind = BOX_KIND::NONE;
			}

			Offer_CompositionResourceDrag(
				label.c_str(),
				[&]() -> COMPOSITION_TRANSFER
				{
					if (!effect.strStatus.empty())
					{
						return {};
					}

					auto transfer = std::make_shared<COMPOSITION_EFFECT_TRANSFER>();
					transfer->label = label;
					COMPOSITION_EFFECT_ITEM item;
					item.resourceKind = effect.eKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "GROUP" : "LEAF";
					item.resourceId = effect.strResourceId;
					item.displayName = label;
					transfer->items.push_back(std::move(item));
					return transfer;
				});
			ImGui::EndDisabled();

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip("%s\n%s", effect.strResourceId.c_str(), effect.strStatus.c_str());
			}

			ImGui::PopID();
		}

		ImGui::PopID();
	}

	ImGui::EndChild();

	const bool target = Effect_TargetInstance() != nullptr;
	ImGui::BeginDisabled(!target || m_SelectedEffectResource.empty());

	// 판단 3. ‘Play Effect’에 선택 입력이 들어온 프레임에만 Play_SelectedEffect을 호출한다.
	if (ImGui::Button("Play Effect"))
	{
		Play_SelectedEffect();
	}

	ImGui::SameLine();

	if (ImGui::Button("Append Effect"))
	{
		Append_SelectedEffect();
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Play previews the model and selected Effect together. Append adds the Effect at 0 ms; Save keeps it in this Motion.");

	if (!target)
	{
		ImGui::TextWrapped("Select an Object with a Default Motion, or one of its child Motions.");
	}

	if (m_EffectPreviewDocument)
	{
		ImGui::TextDisabled("Temporary Effect preview. Append to keep this Effect.");
	}

	if (!m_EffectResourceStatus.empty())
	{
		ImGui::TextWrapped("%s", m_EffectResourceStatus.c_str());
	}
}

// staged의 내용을 m_Document로 이동해 보관한다. Build_SelectedEffectCandidate에 staged, instanceId를 인자로 전달한다.
bool CWorldObjectTool::Append_SelectedEffect()
{
	CWorldSequenceDocument staged;
	string instanceId;

	// 판단 1. staged.Find_Instance도 instanceId를 사용하므로 먼저 Build_SelectedEffectCandidate의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Build_SelectedEffectCandidate(staged, instanceId))
	{
		return false;
	}

	const auto* instance = staged.Find_Instance(instanceId);

	m_SelectedEffectRow = staged.Find_Template(instance->templateId)->effectTracks.size() - 1u;
	m_SelectedInstance = instanceId;
	m_Document = std::move(staged);
	Mark_Dirty();
	m_Status = "Effect appended at 0 ms with the model. Play the Motion, adjust Effect Rows, then Save.";

	return true;
}

// true 값을 m_PlayAfterPreparation에 기록한다. instanceId를 Begin_EffectPreview에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CWorldObjectTool::Play_SelectedEffect()
{
	CWorldSequenceDocument staged;
	string instanceId;
	const auto* instance = Effect_TargetInstance();
	const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;
	const string kind = m_SelectedEffectAuthored                                 ? "V1_EFFECT"
						: m_SelectedEffectKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "GROUP"
																				 : "LEAF";
	const bool alreadyAppended =
		sequence && std::any_of(
						sequence->effectTracks.begin(),
						sequence->effectTracks.end(),
						[&](const auto& row)
						{
							return row.resourceKind == kind && row.resourceId == m_SelectedEffectResource;
						});

	if (alreadyAppended)
	{
		staged = m_Document;
		instanceId = instance->instanceId;

		if (!staged.Validate(m_MapTargets, m_DeployTargets, m_Status))
		{
			return false;
		}
	}
	// 판단 1. Prepare_PreviewEffects도 instanceId를 사용하므로 먼저 Build_SelectedEffectCandidate의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	else if (!Build_SelectedEffectCandidate(staged, instanceId))
	{
		return false;
	}

	m_PlayAfterPreparation = true;

	const auto* group = Preview_Group();

	if (!Prepare_PreviewEffects(staged, group ? group->objectId : instanceId))
	{
		if (m_PreviewPreparationPending)
		{
			m_PendingEffectPreviewDocument = std::move(staged);
			m_PendingEffectInstance = instanceId;
			return true;
		}

		return false;
	}

	return Begin_EffectPreview(std::move(staged), instanceId);
}

// m_Document 값을 인자 staged에 기록한다. ResolveTransferredEffectDuration에 kind, m_SelectedEffectResource, durationMs를 인자로 전달한다.
bool CWorldObjectTool::Build_SelectedEffectCandidate(CWorldSequenceDocument& staged, string& instanceId)
{
	const auto* instance = Effect_TargetInstance();
	const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	// 판단 1. sequence의 멤버 sequenceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!sequence || m_SelectedEffectResource.empty())
	{
		m_Status = "Select an Object Motion and an Effect.";
		return false;
	}

	uint32_t durationMs = 0u;
	const string kind = m_SelectedEffectAuthored                                 ? "V1_EFFECT"
						: m_SelectedEffectKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "GROUP"
																				 : "LEAF";

	if (!ResolveTransferredEffectDuration(kind, m_SelectedEffectResource, durationMs, m_Status))
	{
		return false;
	}

	staged = m_Document;
	auto* edited = staged.Find_Template(sequence->sequenceId);
	WORLD_SEQUENCE_EFFECT_TRACK row;
	uint32_t serial = 1u;

	do
	{
		row.effectTrackId = "effect." + std::to_string(serial++);
	} while (std::any_of(
		edited->effectTracks.begin(),
		edited->effectTracks.end(),
		[&](const auto& value)
		{
			return value.effectTrackId == row.effectTrackId;
		}));

	row.slotId = instance->bindings.front().slotId;
	row.resourceKind = m_SelectedEffectAuthored                                 ? "V1_EFFECT"
					   : m_SelectedEffectKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "GROUP"
																				: "LEAF";
	row.resourceId = m_SelectedEffectResource;
	row.timing = "TIME";
	row.startMs = 0u;
	row.followObject = true;
	row.durationMs = durationMs;
	WORLD_OBJECT_TRAVEL_DRAFT travel;
	string travelStatus;
	const bool preserveTravel = ObjectTravel::Read(*edited, false, travel, travelStatus);
	edited->effectTracks.push_back(row);

	if (preserveTravel)
	{
		WORLD_SEQUENCE_TEMPLATE rebuilt;

		if (!ObjectTravel::Build(*edited, travel, rebuilt, m_Status))
		{
			return false;
		}

		*edited = std::move(rebuilt);
	}

	if (!staged.Validate(m_MapTargets, m_DeployTargets, m_Status))
	{
		return false;
	}

	instanceId = instance->instanceId;

	return true;
}

// 호출 위치 · CWorldObjectTool::Insert_CompositionEffects
// m_Document.Find_ObjectResource에 m_SelectedObject를 인자로 전달한다.
const WORLD_SEQUENCE_INSTANCE* CWorldObjectTool::Effect_TargetInstance() const
{
	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
	const auto* instance = m_Document.Find_Instance(
		m_SelectedInstance.empty() && resource ? resource->defaultMotionInstanceId : m_SelectedInstance);

	return instance && instance->enabled && instance->bindings.size() == 1u &&
				   instance->bindings.front().targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE
			   ? instance
			   : nullptr;
}

// 화면의 “Duplicate Selected Effect” 항목의 입력 분기에서 Duplicate_TimelineBox를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_EffectRows(WORLD_SEQUENCE_TEMPLATE& sequence)
{
	if (!ImGui::CollapsingHeader("Effect Rows", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	if (sequence.effectTracks.empty())
	{
		ImGui::TextWrapped("Choose an Effect in Object Resources, then Append Effect to play it with this model.");
		return;
	}

	m_SelectedEffectRow = (std::min)(m_SelectedEffectRow, sequence.effectTracks.size() - 1u);

	for (size_t index = 0; index < sequence.effectTracks.size(); ++index)
	{
		const auto& row = sequence.effectTracks[index];
		const auto label = row.resourceId + "##" + row.effectTrackId;

		if (ImGui::Selectable(label.c_str(), m_SelectedBoxKind == BOX_KIND::EFFECT && m_SelectedEffectRow == index))
		{
			m_SelectedEffectRow = index;
			m_SelectedBoxKind = BOX_KIND::EFFECT;
		}
	}

	// 판단 1. ‘Duplicate Selected Effect’에 선택 입력이 들어온 프레임에만 Duplicate_TimelineBox을 호출한다.
	if (ImGui::Button("Duplicate Selected Effect"))
	{
		Duplicate_TimelineBox(sequence, false, m_SelectedEffectRow);
		return;
	}

	auto& row = sequence.effectTracks[m_SelectedEffectRow];
	bool changed = false;
	int timing = row.timing == "MOTION_END" ? 0 : 1;

	if (ImGui::Combo("Effect Trigger", &timing, "Motion End\0At Time\0"))
	{
		row.timing = timing == 0 ? "MOTION_END" : "TIME";
		row.startMs = 0u;
		changed = true;
	}

	if (timing == 1)
	{
		changed |= EditUInt("Effect Start (ms)", row.startMs, sequence.durationMs);
	}
	else
	{
		ImGui::TextDisabled("Follows Motion Lifetime: %u ms", sequence.durationMs);
	}

	changed |= EditUInt("Effect Window (ms)", row.durationMs, CWorldSequenceDocument::MAX_DURATION_MS, 1);

	if (row.resourceKind == "V1_EFFECT")
	{
		if (ImGui::Checkbox("Fit Effect lifetime to box", &row.fitEffectToDuration))
		{
			if (row.fitEffectToDuration)
			{
				row.loopEffectToDuration = false;
			}

			changed = true;
		}

		if (ImGui::Checkbox("Loop Effect through window", &row.loopEffectToDuration))
		{
			if (row.loopEffectToDuration)
			{
				row.fitEffectToDuration = false;
			}

			changed = true;
		}

		if (row.fitEffectToDuration)
		{
			ImGui::TextDisabled(
				"Play the source Effect once over this window; its Object and bone keep their Motion clock.");
		}

		if (row.loopEffectToDuration)
		{
			ImGui::TextDisabled(
				"Keep the source speed: repeat finite Effects, or sustain native infinite emitters until this window ends.");
		}
	}

	changed |= ImGui::DragFloat3("Effect Offset (m)", &row.positionOffset.x, .01f);
	changed |= ImGui::DragFloat3("Effect Rotation (deg)", &row.rotationDegrees.x, .5f);
	changed |=
		ImGui::DragFloat3("Effect Scale", &row.scale.x, .01f, .001f, 1000.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
	changed |= ImGui::Checkbox("Follow Object", &row.followObject);
	changed |= ImGui::Checkbox("Inherit Object Rotation", &row.inheritObjectRotation);

	if (!row.inheritObjectRotation)
	{
		ImGui::TextDisabled("Follow position and group facing while the model spins independently.");
	}

	array<char, 256> bone{};
	std::snprintf(bone.data(), bone.size(), "%s", row.bone.c_str());

	if (ImGui::InputText("Effect Bone (empty = root)", bone.data(), bone.size()))
	{
		row.bone = bone.data();
		changed = true;
	}

	ImGui::TextWrapped(
		"At Time 0 starts with each emitted model. Follow Object tracks its pose; disable it to keep the Effect at the trigger position.");

	if (ImGui::Button("Remove Selected Effect Row") &&
		Remove_TimelineBox(sequence, BOX_KIND::EFFECT, m_SelectedEffectRow))
	{
		return;
	}

	if (changed)
	{
		Mark_Dirty();
	}
}

// 화면의 “Add Rectangle Collider” 항목의 입력 분기에서 Append_ColliderTrack를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_ColliderRows(WORLD_SEQUENCE_TEMPLATE& sequence)
{
	if (!ImGui::CollapsingHeader("Collider Rows", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	// 판단 1. ‘Add Rectangle Collider’에 선택 입력이 들어온 프레임에만 Append_ColliderTrack을 호출한다.
	if (ImGui::Button("Add Rectangle Collider"))
	{
		Append_ColliderTrack(sequence);
		return;
	}

	if (sequence.colliderTracks.empty())
	{
		ImGui::TextWrapped(
			"Add a rectangle to this Map-anchored Motion. Its active window repeats with each object emission.");
		return;
	}

	m_SelectedColliderRow = (std::min)(m_SelectedColliderRow, sequence.colliderTracks.size() - 1u);

	for (size_t index = 0; index < sequence.colliderTracks.size(); ++index)
	{
		const auto& row = sequence.colliderTracks[index];
		const auto label = row.colliderTrackId + " / " + row.behavior;

		if (ImGui::Selectable(label.c_str(), m_SelectedBoxKind == BOX_KIND::COLLIDER && m_SelectedColliderRow == index))
		{
			m_SelectedColliderRow = index;
			m_SelectedBoxKind = BOX_KIND::COLLIDER;
		}
	}

	if (ImGui::Button("Duplicate Selected Collider"))
	{
		Duplicate_ColliderTrack(sequence, m_SelectedColliderRow);
		return;
	}

	ImGui::SameLine();

	if (ImGui::Button("Remove Selected Collider"))
	{
		Remove_TimelineBox(sequence, BOX_KIND::COLLIDER, m_SelectedColliderRow);
		return;
	}

	auto edited = sequence.colliderTracks[m_SelectedColliderRow];
	ImGui::TextDisabled("%s / slot %s", edited.colliderTrackId.c_str(), edited.slotId.c_str());
	bool changed = EditUInt("Collider Start (ms)", edited.startMs, sequence.durationMs - 1u);
	changed |= EditUInt("Collider Duration (ms)", edited.durationMs, sequence.durationMs, 1u);
	changed |= ImGui::DragFloat3(
		"Collider Offset (m)",
		&edited.positionOffset.x,
		.01f,
		-100000.f,
		100000.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	int shape = edited.shape == "CYLINDER" ? 1 : 0;
	ImGui::BeginDisabled(edited.behavior == "HOOK_CAPTURE");

	if (ImGui::Combo("Collider Shape", &shape, "Box\0Cylinder\0"))
	{
		edited.shape = shape == 1 ? "CYLINDER" : "BOX";

		if (shape == 1)
		{
			edited.halfExtents.x = edited.halfExtents.z = (std::max)(edited.halfExtents.x, edited.halfExtents.z);
		}

		changed = true;
	}

	ImGui::EndDisabled();

	if (edited.shape == "CYLINDER")
	{
		if (ImGui::DragFloat(
				"Collider Radius (m)",
				&edited.halfExtents.x,
				.01f,
				.0011f,
				1000.f,
				"%.4f",
				ImGuiSliderFlags_AlwaysClamp))
		{
			edited.halfExtents.z = edited.halfExtents.x;
			changed = true;
		}

		changed |= ImGui::DragFloat(
			"Collider Half Height (m)",
			&edited.halfExtents.y,
			.01f,
			.0011f,
			1000.f,
			"%.4f",
			ImGuiSliderFlags_AlwaysClamp);
	}
	else
	{
		changed |= ImGui::DragFloat3(
			"Collider Half Extents (m)",
			&edited.halfExtents.x,
			.01f,
			.0011f,
			1000.f,
			"%.4f",
			ImGuiSliderFlags_AlwaysClamp);
		changed |= ImGui::DragFloat(
			"Collider Yaw (deg)",
			&edited.yawDegrees,
			.5f,
			-36000.f,
			36000.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp);
	}

	int behavior = edited.behavior == "HOOK_CAPTURE" ? 2 : edited.behavior == "INSTANT_DEATH" ? 1 : 0;

	if (ImGui::Combo("Collider Behavior", &behavior, "Damage\0Instant Death\0Hook Capture\0"))
	{
		edited.behavior = behavior == 2 ? "HOOK_CAPTURE" : behavior == 1 ? "INSTANT_DEATH" : "DAMAGE";
		edited.damagePercent = behavior == 0 ? 20.f : 0.f;

		if (behavior != 2)
		{
			edited.gripLocalOffset = {};
			edited.attachmentBone.clear();
		}
		else
		{
			edited.shape = "BOX";
		}

		changed = true;
	}

	if (edited.behavior == "DAMAGE")
	{
		int percent = static_cast<int>(edited.damagePercent);

		if (ImGui::InputInt("Damage (% max HP)", &percent))
		{
			edited.damagePercent = static_cast<f32_t>(percent);
			changed = true;
		}
	}

	if (edited.behavior == "HOOK_CAPTURE")
	{
		changed |= ImGui::DragFloat3(
			"Grip Offset (m)",
			&edited.gripLocalOffset.x,
			.01f,
			-100000.f,
			100000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		array<char, 257> bone{};
		std::snprintf(bone.data(), bone.size(), "%s", edited.attachmentBone.c_str());

		if (ImGui::InputText("Grip Bone (empty = root)", bone.data(), bone.size()))
		{
			edited.attachmentBone = bone.data();
			changed = true;
		}

		ImGui::TextWrapped(
			"Grip Offset uses meters after the model import scale and before Object scale. A named bone requires an animated model and an existing bone.");
	}

	ImGui::TextWrapped(
		"Cylinder uses Radius and Half Height; Box uses Half Extents and Collider Yaw. Ground collision ignores visual mesh spin. Hook Capture requires Box. Start + Duration must fit inside Motion Lifetime.");

	if (!changed)
	{
		return;
	}

	auto candidate = m_Document;
	auto* staged = candidate.Find_Template(sequence.sequenceId);
	staged->colliderTracks[m_SelectedColliderRow] = std::move(edited);
	string reason;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, reason))
	{
		m_Status = "Collider edit refused: " + reason + " Existing Collider preserved.";
		return;
	}

	sequence = std::move(*staged);
	m_SelectedBoxKind = BOX_KIND::COLLIDER;
	Mark_Dirty();
	m_Status = "Collider updated in the local draft. Save commits the change.";
}

// 선택한 모션의 전체 구간에 고유 ID를 가진 충돌체 트랙을 추가한다. 대상을 확인하고 문서 검증에 성공한 사본만 변경 상태로 반영한다.
bool CWorldObjectTool::Append_ColliderTrack(WORLD_SEQUENCE_TEMPLATE& sequence)
{
	const auto* instance = m_Document.Find_Instance(m_SelectedInstance);

	// 판단 1. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!instance || instance->templateId != sequence.sequenceId || instance->anchorKind != "WORLD" ||
		instance->bindings.size() != 1u ||
		instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
	{
		m_Status = "Add Collider requires one Map-anchored Object binding. Existing draft preserved.";
		return false;
	}

	const auto& binding = instance->bindings.front();
	const auto* resource = m_Document.Find_ObjectResource(binding.targetId);

	// 판단 2. sequence.tracks의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!resource || resource->anchorKind != "WORLD" ||
		std::none_of(
			sequence.tracks.begin(),
			sequence.tracks.end(),
			[&](const auto& row)
			{
				return row.slotId == binding.slotId;
			}))
	{
		m_Status = "Add Collider requires the Object's Map anchor and Transform track. Existing draft preserved.";
		return false;
	}

	if (sequence.tracks.size() + sequence.animationTracks.size() + sequence.effectTracks.size() +
			sequence.colliderTracks.size() >=
		CWorldSequenceDocument::MAX_TRACK_COUNT)
	{
		m_Status = "The Motion has reached its 32-track limit. Existing draft preserved.";
		return false;
	}

	auto candidate = m_Document;
	auto* staged = candidate.Find_Template(sequence.sequenceId);
	WORLD_SEQUENCE_COLLIDER_TRACK row;
	uint32_t ordinal = 1u;

	do
	{
		row.colliderTrackId = "collider." + std::to_string(ordinal++);
	} while (std::any_of(
		staged->colliderTracks.begin(),
		staged->colliderTracks.end(),
		[&](const auto& existing)
		{
			return existing.colliderTrackId == row.colliderTrackId;
		}));

	row.slotId = binding.slotId;
	row.durationMs = sequence.durationMs;
	staged->colliderTracks.push_back(row);
	string reason;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, reason))
	{
		m_Status = "Add Collider refused: " + reason + " Existing draft preserved.";
		return false;
	}

	sequence = std::move(*staged);
	m_SelectedColliderRow = sequence.colliderTracks.size() - 1u;
	m_SelectedBoxKind = BOX_KIND::COLLIDER;
	Mark_Dirty();
	m_Status = "Collider added for the full Motion. Adjust its rectangle, timing and behavior, then Save.";

	return true;
}

// 호출 위치 · CWorldObjectTool::Render_ColliderRows
bool CWorldObjectTool::Duplicate_ColliderTrack(WORLD_SEQUENCE_TEMPLATE& sequence, const size_t index)
{
	// 판단 1. 선택한 충돌체 트랙의 복제를 문서에 요청하고 성공 시 초안을 수정 상태로 표시해 저장할 수 있게 한다.
	size_t selected = 0u;

	if (!m_Document
			 .Duplicate_ColliderTrack(sequence.sequenceId, index, m_MapTargets, m_DeployTargets, selected, m_Status))
	{
		return false;
	}

	m_SelectedColliderRow = selected;
	m_SelectedBoxKind = BOX_KIND::COLLIDER;
	Mark_Dirty();
	m_Status += " Save commits the draft.";

	return true;
}

// slotId가 비어 있는 경우 false를 반환한다. candidate의 내용을 m_Document로 이동해 보관한다. candidate.Find_Instance에 m_SelectedInstance를 인자로 전달한다.
bool CWorldObjectTool::Append_SelectedAnimation()
{
	const auto selectedClip = m_SelectedAnimationClip;

	Refresh_AnimationResources();

	if (!m_AnimationCatalogReady)
	{
		m_Status = m_AnimationResourceStatus;
		return false;
	}

	const auto found = std::find_if(
		m_AnimationResources.begin(),
		m_AnimationResources.end(),
		[&](const auto& clip)
		{
			return clip.clipName == selectedClip;
		});

	if (selectedClip.empty() || found == m_AnimationResources.end())
	{
		m_Status = "Select an available native animation first; the current object pattern is unchanged.";
		return false;
	}

	const double nativeMs = std::ceil(found->durationMs);

	// 판단 1. nativeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(nativeMs) || nativeMs < 1. || nativeMs > CWorldSequenceDocument::MAX_DURATION_MS)
	{
		m_Status = "The selected animation exceeds the supported 600-second pattern lifetime.";
		return false;
	}

	const uint32_t clipMs = static_cast<uint32_t>(nativeMs);
	CWorldSequenceDocument candidate = m_Document;
	auto* instance = candidate.Find_Instance(m_SelectedInstance);
	auto* sequence = instance ? candidate.Find_Template(instance->templateId) : nullptr;

	// 판단 2. sequence의 멤버 tracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!sequence)
	{
		m_Status = "Select or create a Motion before appending a clip.";
		return false;
	}

	const auto* resource = candidate.Find_ObjectResource(m_SelectedObject);

	if (!resource || resource->modelAssetId != m_AnimationModelAssetId || !resource->animated)
	{
		m_Status = "Assign the animated model on the parent Object before appending its clips.";
		return false;
	}

	string slotId;

	for (const auto& binding : instance->bindings)
	{
		if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE || binding.targetId != m_SelectedObject)
		{
			continue;
		}

		if (!slotId.empty())
		{
			m_Status = "This pattern has multiple bindings for the selected object; choose a single-object pattern.";
			return false;
		}

		slotId = binding.slotId;
	}

	// 판단 3. 빈 슬롯 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (slotId.empty())
	{
		m_Status = "The selected pattern does not bind the selected object. Existing draft preserved.";
		return false;
	}

	if (sequence->tracks.size() + sequence->animationTracks.size() + sequence->effectTracks.size() +
			sequence->colliderTracks.size() >=
		CWorldSequenceDocument::MAX_TRACK_COUNT)
	{
		m_Status = "The pattern has reached its track limit. Existing draft preserved.";
		return false;
	}

	const bool firstOfSlot = std::none_of(
		sequence->animationTracks.begin(),
		sequence->animationTracks.end(),
		[&](const auto& clip)
		{
			return clip.slotId == slotId;
		});
	const bool pristine = firstOfSlot && sequence->animationTracks.empty() && m_PristinePatternId == m_SelectedInstance;
	const uint32_t oldDuration = sequence->durationMs;
	const uint32_t startMs = firstOfSlot ? 0u : oldDuration;

	if (startMs > CWorldSequenceDocument::MAX_DURATION_MS - clipMs)
	{
		m_Status = "Appending this clip would exceed the 600-second pattern lifetime. Existing draft preserved.";
		return false;
	}

	const uint32_t duration = pristine ? clipMs : (std::max)(oldDuration, startMs + clipMs);

	// 판단 4. track.keys에 넣을 값은 sequence->tracks의 각 항목에서 가져온다.
	for (auto& track : sequence->tracks)
	{
		// 판단 4-1. track.keys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (track.keys.empty())
		{
			m_Status = "The pattern has an empty Transform track. Existing draft preserved.";
			return false;
		}

		if (pristine)
		{
			track.keys.back().timeMs = duration;
		}
		else if (duration > oldDuration)
		{
			if (track.keys.size() >= CWorldSequenceDocument::MAX_KEY_COUNT)
			{
				m_Status = "Extending this pattern would exceed its Transform key limit. Existing draft preserved.";
				return false;
			}

			// Preserve every authored time; extend only the final held pose.
			auto endpoint = track.keys.back();
			endpoint.timeMs = duration;
			track.keys.push_back(endpoint);
		}
	}

	WORLD_SEQUENCE_ANIMATION_TRACK animation;
	animation.slotId = slotId;
	animation.clipName = selectedClip;
	animation.startMs = startMs;
	animation.playbackRate = 1.f;
	animation.loop = false;
	animation.holdLastFrame = true;
	sequence->animationTracks.push_back(std::move(animation));
	sequence->durationMs = duration;
	string status;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, status))
	{
		m_Status = "Animation append refused: " + status + ". Existing draft preserved.";
		return false;
	}

	m_Document = std::move(candidate);
	Mark_Dirty();
	m_Status = "Appended " + selectedClip + " at " + std::to_string(startMs) +
			   " ms. Play in Object Sequencer, tune in Object Detail, then Save.";

	return true;
}

// 선택한 타임라인 박스를 복제하고 성공한 경우에만 문서를 수정 상태로 표시한다.
bool CWorldObjectTool::Duplicate_TimelineBox(WORLD_SEQUENCE_TEMPLATE& sequence, bool animation, size_t index)
{
	// 판단 1. m_SelectedBoxKind 갱신에 필요한 index의 조건을 먼저 확인한다. index >= (animation ?
	// sequence.animationTracks.size() : sequence.effectTracks.size())인 경우에는 false를 반환한다.
	if (index >= (animation ? sequence.animationTracks.size() : sequence.effectTracks.size()))
	{
		m_Status = "The selected box no longer exists in this Motion.";
		return false;
	}

	size_t selected = 0u;

	if (!m_Document.Duplicate_TimelineBox(
			sequence.sequenceId,
			animation,
			index,
			m_MapTargets,
			m_DeployTargets,
			selected,
			m_Status))
	{
		return false;
	}

	m_SelectedBoxKind = animation ? BOX_KIND::ANIMATION : BOX_KIND::EFFECT;

	// 판단 2. animation에 따라 실행 대상이 갈린다. 이 조건이면 m_SelectedAnimationRow 갱신을 수행하고 반대쪽은 m_SelectedEffectRow
	// 갱신을 수행한다.
	if (animation)
	{
		m_SelectedAnimationRow = selected;
	}
	else
	{
		m_SelectedEffectRow = selected;
	}

	Mark_Dirty();
	m_Status += " Save commits the draft.";

	return true;
}

// 선택한 Motion의 후보 사본에서 한 행만 지운다. 검증 뒤 템플릿 값만 교체해 열린 상세의 참조를 보존한다.
bool CWorldObjectTool::Remove_TimelineBox(WORLD_SEQUENCE_TEMPLATE& sequence, BOX_KIND kind, size_t index)
{
	if (m_PublishProcess)
	{
		m_Status = "Wait for the current Object publish before deleting a box.";
		return false;
	}

	auto candidate = m_Document;
	auto* edited = candidate.Find_Template(sequence.sequenceId);

	// 판단 1. edited의 멤버 animationTracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!edited)
	{
		m_Status = "The selected Motion is unavailable.";
		return false;
	}

	string reason;
	size_t* selectedRow = nullptr;

	// 판단 2. index를 edited->animationTracks의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (kind == BOX_KIND::ANIMATION && index < edited->animationTracks.size())
	{
		const string slot = edited->animationTracks[index].slotId;
		edited->animationTracks.erase(edited->animationTracks.begin() + index);

		auto first = edited->animationTracks.end();

		for (auto it = edited->animationTracks.begin(); it != edited->animationTracks.end(); ++it)
		{
			if (it->slotId == slot && (first == edited->animationTracks.end() || it->startMs < first->startMs))
			{
				first = it;
			}
		}

		// 판단 2-1. first가 edited->animationTracks의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (first != edited->animationTracks.end())
		{
			first->startMs = 0u;
		}

		selectedRow = &m_SelectedAnimationRow;
	}
	else if (kind == BOX_KIND::EFFECT && index < edited->effectTracks.size())
	{
		WORLD_OBJECT_TRAVEL_DRAFT travel;
		const bool preserveTravel = ObjectTravel::Read(sequence, false, travel, reason);
		edited->effectTracks.erase(edited->effectTracks.begin() + index);

		if (preserveTravel)
		{
			WORLD_SEQUENCE_TEMPLATE rebuilt;

			// 판단 2-2. candidate.Validate도 reason를 사용하므로 먼저 Build의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!ObjectTravel::Build(*edited, travel, rebuilt, reason))
			{
				m_Status = "Effect removal refused: " + reason;
				return false;
			}

			*edited = std::move(rebuilt);
		}

		selectedRow = &m_SelectedEffectRow;
	}
	else if (kind == BOX_KIND::COLLIDER && index < edited->colliderTracks.size())
	{
		edited->colliderTracks.erase(edited->colliderTracks.begin() + index);
		selectedRow = &m_SelectedColliderRow;
	}
	else
	{
		m_Status = "Select an Animation, Effect or Collider box to delete.";
		return false;
	}

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, reason))
	{
		m_Status = "Box removal refused: " + reason;
		return false;
	}

	sequence = std::move(*edited);

	// 판단 3. 앞 행을 지우면 같은 선택의 순번만 당긴다. 선택 자체를 지웠을 때만 Motion 상세로 돌아간다.
	if (*selectedRow > index)
	{
		--*selectedRow;
	}
	else if (*selectedRow == index)
	{
		*selectedRow = 0u;

		if (m_SelectedBoxKind == kind)
		{
			m_SelectedBoxKind = BOX_KIND::NONE;
		}
	}

	Mark_Dirty();
	m_Status = "Box removed from the Motion. Save commits the draft.";

	return true;
}

// 호출 위치 · CWorldObjectTool::Render_KeyEditor
// index 값이 sequence.animationTracks.size() 이상인 경우 false를 반환한다. m_Document.Find_Instance에 m_SelectedInstance를 인자로 전달한다.
bool CWorldObjectTool::Split_AnimationAtCursor(WORLD_SEQUENCE_TEMPLATE& sequence, const size_t index)
{
	// 판단 1. index를 sequence.animationTracks의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (index >= sequence.animationTracks.size())
	{
		return false;
	}

	Refresh_AnimationResources();

	const auto& current = sequence.animationTracks[index];
	const auto native = std::find_if(
		m_AnimationResources.begin(),
		m_AnimationResources.end(),
		[&](const auto& row)
		{
			return row.clipName == current.clipName;
		});

	if (!m_AnimationCatalogReady || native == m_AnimationResources.end() || current.loop)
	{
		m_Status = "Split requires an available native clip with Range Loop off. The draft is unchanged.";
		return false;
	}

	const auto* instance = m_Document.Find_Instance(m_SelectedInstance);
	const double cursor = instance ? (double(m_ClockMs) - instance->startDelayMs) * instance->playbackSpeed : -1.;
	uint32_t end = sequence.durationMs;

	for (const auto& next : sequence.animationTracks)
	{
		if (next.slotId == current.slotId && next.startMs > current.startMs)
		{
			end = (std::min)(end, next.startMs);
		}
	}

	// 판단 2. cursor가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(cursor) || cursor <= current.startMs || cursor >= end)
	{
		m_Status = "Place the playhead inside the selected animation box before splitting.";
		return false;
	}

	const uint32_t cut = static_cast<uint32_t>(std::lround(cursor));
	const double sourceEnd =
		current.sourceEndMs ? (std::min)(double(current.sourceEndMs), native->durationMs) : native->durationMs;
	const double source = current.sourceStartMs + (double(cut) - current.startMs) * current.playbackRate;
	const uint32_t sourceCut = static_cast<uint32_t>(std::lround(source));

	if (cut <= current.startMs || cut >= end || sourceCut <= current.sourceStartMs || sourceCut >= sourceEnd)
	{
		m_Status = "The playhead must be inside moving source frames, before the held last pose.";
		return false;
	}

	auto candidate = m_Document;
	auto* staged = candidate.Find_Template(sequence.sequenceId);
	auto second = staged->animationTracks[index];
	second.startMs = cut;
	second.sourceStartMs = sourceCut;
	staged->animationTracks[index].sourceEndMs = sourceCut;
	staged->animationTracks.insert(staged->animationTracks.begin() + index + 1u, std::move(second));
	string status;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, status))
	{
		m_Status = "Split refused: " + status + ". Existing draft preserved.";
		return false;
	}

	sequence = std::move(*staged);
	m_SelectedBoxKind = BOX_KIND::ANIMATION;
	m_SelectedAnimationRow = index + 1u;
	Mark_Dirty();
	m_Status = "Split at the playhead. Source frames remain consecutive; other tracks keep their timing.";

	return true;
}

// 호출 위치 · CWorldObjectTool::Render_KeyEditor
// index 값이 sequence.animationTracks.size() 이상인 경우 또는 endMs 값이 edited.startMs 이하인 경우 false를 반환한다. candidate.Find_Template에 sequence.sequenceId를 인자로 전달한다.
bool CWorldObjectTool::Apply_AnimationEdit(
	WORLD_SEQUENCE_TEMPLATE& sequence,
	const size_t index,
	const WORLD_SEQUENCE_ANIMATION_TRACK& edited,
	const uint32_t endMs)
{
	// 판단 1. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
	if (index >= sequence.animationTracks.size() || endMs <= edited.startMs)
	{
		return false;
	}

	auto candidate = m_Document;
	auto* staged = candidate.Find_Template(sequence.sequenceId);
	const auto original = staged->animationTracks[index];
	size_t nextIndex = staged->animationTracks.size();

	for (size_t i = 0; i < staged->animationTracks.size(); ++i)
	{
		if (i != index && staged->animationTracks[i].slotId == original.slotId &&
			staged->animationTracks[i].startMs > original.startMs &&
			(nextIndex == staged->animationTracks.size() ||
			 staged->animationTracks[i].startMs < staged->animationTracks[nextIndex].startMs))
		{
			nextIndex = i;
		}
	}

	staged->animationTracks[index] = edited;

	// 판단 2. nextIndex를 staged->animationTracks의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (nextIndex < staged->animationTracks.size())
	{
		staged->animationTracks[nextIndex].startMs = endMs;
	}
	else if (endMs != staged->durationMs)
	{
		uint32_t required = 0u;

		if (endMs < staged->durationMs && !Animation_EndMs(*staged, true, required))
		{
			return false;
		}

		if (!candidate.Resize_TimelineDuration(
				sequence.sequenceId,
				endMs,
				required,
				m_MapTargets,
				m_DeployTargets,
				m_Status))
		{
			return false;
		}

		staged = candidate.Find_Template(sequence.sequenceId);
	}

	string status;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, status))
	{
		m_Status = "Animation edit refused: " + status + ". Existing draft preserved.";
		return false;
	}

	// The surrounding Detail pane holds this template reference.
	sequence = std::move(*staged);
	Mark_Dirty();

	return true;
}

// CActorCatalog::Build_DerivedModelLoadDescription에 load, m_Status를 인자로 전달한다.
bool CWorldObjectTool::Stage_SelectedModel(CWorldSequenceDocument& candidate)
{
	auto* resource = candidate.Find_ObjectResource(m_SelectedObject);

	// 판단 1. resource의 멤버 objectId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!resource || !resource->sequenceInstanceId.empty() || !m_AnimationCatalogReady ||
		m_AnimationObjectId != m_SelectedObject || m_AnimationModelAssetId.empty())
	{
		m_Status = "Select an available physical WModel for this object first.";
		return false;
	}

	// A resource can own several saved patterns. Keep all of their clip bindings valid.
	for (const auto& instance : candidate.Get_Instances())
	{
		const auto* sequence = candidate.Find_Template(instance.templateId);

		// 판단 2. sequence의 멤버 animationTracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!sequence)
		{
			continue;
		}

		for (const auto& binding : instance.bindings)
		{
			if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
				binding.targetId != resource->objectId)
			{
				continue;
			}

			for (const auto& animation : sequence->animationTracks)
			{
				// 판단 3. 이번 순회가 찾는 슬롯 ID는 binding다. animation.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (animation.slotId != binding.slotId)
				{
					continue;
				}

				if (std::none_of(
						m_AnimationResources.begin(),
						m_AnimationResources.end(),
						[&](const auto& clip)
						{
							return clip.clipName == animation.clipName;
						}))
				{
					m_Status = "Model change refused: pattern '" + sequence->displayName + "' uses '" +
							   animation.clipName + "', which is absent from " + m_AnimationModelAssetId +
							   ". Existing model and patterns are unchanged.";
					return false;
				}
			}
		}
	}

	resource->modelAssetId = m_AnimationModelAssetId;
	resource->animated = !m_AnimationResources.empty();

	if (!resource->materialSourceModelAssetId.empty())
	{
		Engine::MODEL_ASSET_LOAD_DESC load;

		if (!CActorCatalog::Build_DerivedModelLoadDescription(
				resource->modelAssetId,
				resource->materialSourceModelAssetId,
				load,
				m_Status))
		{
			m_Status = "Model change refused: " + m_Status + ". Existing model and patterns preserved.";
			return false;
		}
	}

	return true;
}

// m_SelectedInstance가 비어 있지 않은 경우 false를 반환한다. candidate의 내용을 m_Document로 이동해 보관한다. Stage_SelectedModel에 candidate를 인자로 전달한다.
bool CWorldObjectTool::Assign_SelectedModel()
{
	if (!m_SelectedInstance.empty())
	{
		m_Status = "Select the parent Object to assign its shared model.";
		return false;
	}

	Refresh_AnimationResources();

	if (!m_AnimationCatalogReady)
	{
		m_Status = m_AnimationResourceStatus;
		return false;
	}

	CWorldSequenceDocument candidate = m_Document;

	// 판단 1. m_Document 갱신에 필요한 candidate의 조건을 먼저 확인한다. !Stage_SelectedModel(candidate)인 경우에는 false를
	// 반환한다.
	if (!Stage_SelectedModel(candidate))
	{
		return false;
	}

	string status;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, status))
	{
		m_Status = "Model assignment refused: " + status + ". Existing draft preserved.";
		return false;
	}

	const auto pristinePattern = m_PristinePatternId;

	m_Document = std::move(candidate);
	Mark_Dirty();
	// Assigning a model does not edit the newly created pattern's default timing.
	m_PristinePatternId = pristinePattern;
	m_Status = "Shared model assigned. Create or select a Motion, then Append Clip or edit Transform/Physics.";

	return true;
}

// Map과 시퀀서의 일반·상세 패널이 같은 월드 오브젝트 미리보기, ImGui ID, 포커스 규칙을 사용한다.
void CWorldObjectTool::Begin_WorkbenchPane(const COMPOSITION_WORKBENCH_PANE pane)
{
	Render_ColliderPreview();
	ImGui::PushID("WorldObjectWorkbenchSession");

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		m_CompositionResourceFocused = pane == COMPOSITION_WORKBENCH_PANE::RESOURCES;
	}

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsMouseClicked(0))
	{
		m_InteractionRequested = true;
	}
}

// 화면의 “Edit Parent Object” 항목의 입력 분기에서 Select_Object를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_Detail()
{
	if (const auto* folder = m_Document.Find_ObjectFolder(m_SelectedFolder))
	{
		ImGui::SeparatorText("Parent / Organization");

		if (Render_SaveButton())
		{
			return;
		}

		Render_SaveStatus();

		auto name = folder->displayName;

		if (EditText("Parent Name", name))
		{
			auto candidate = m_Document;
			candidate.Find_ObjectFolder(m_SelectedFolder)->displayName = name;

			if (candidate.Validate_ObjectHierarchy(m_Status))
			{
				m_Document = std::move(candidate);
				m_ResourceTreeView.valid = false;
				m_Document.Touch();
				m_Dirty = true;
			}
		}

		ImGui::TextWrapped("%s", Resource_Label(m_SelectedFolder).c_str());
		ImGui::TextWrapped(
			"Create Object adds a child here. Use Ctrl/Shift selection and Move to Parent to organize existing Objects. Each Object keeps its own model and Motions.");
		return;
	}

	if (auto* group = m_Document.Find_ObjectResource(m_SelectedGroup))
	{
		Render_GroupDetail(*group);
	}

	auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);

	// 판단 1. resource의 멤버 displayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!resource)
	{
		ImGui::TextUnformatted("Select an object resource.");
		return;
	}

	if (m_SelectedInstance.empty())
	{
		Render_ObjectDetail(*resource);
		return;
	}

	ImGui::TextWrapped("Object: %s", resource->displayName.c_str());

	if (Render_SaveButton())
	{
		return;
	}

	if (!Preview_Group())
	{
		ImGui::SameLine();

		// 판단 2. ‘Edit Parent Object’에 선택 입력이 들어온 프레임에만 Select_Object을 호출한다.
		if (ImGui::Button("Edit Parent Object"))
		{
			Select_Object(resource->objectId);
			return;
		}
	}

	Render_SaveStatus();

	const bool alias = !resource->sequenceInstanceId.empty();
	bool changed = false;
	auto* instance = m_Document.Find_Instance(m_SelectedInstance);
	auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	if (!sequence)
	{
		ImGui::TextWrapped("The selected Motion is unavailable. Select its parent Object to continue.");
		return;
	}

	// 판단 3. m_SelectedEffectRow를 sequence->effectTracks의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!alias && m_SelectedBoxKind == BOX_KIND::EFFECT && m_SelectedEffectRow < sequence->effectTracks.size())
	{
		// Effect box selection: show only the Effect editor; rows can be removed, so the index is guarded above.
		const auto& effectRow = sequence->effectTracks[m_SelectedEffectRow];
		ImGui::SeparatorText("Effect Box");
		ImGui::TextDisabled("%s", effectRow.effectTrackId.c_str());
		ImGui::TextWrapped("Resource: %s (%s)", effectRow.resourceId.c_str(), effectRow.resourceKind.c_str());
		ImGui::TextDisabled("Slot: %s", effectRow.slotId.c_str());
		Render_EffectRows(*sequence);

		// 판단 3-1. ‘Edit Motion / Transform Keys’에 선택 입력이 들어온 프레임에만 m_SelectedBoxKind에 BOX_KIND::TRANSFORM
		// 값을 저장한다.
		if (ImGui::Button("Edit Motion / Transform Keys"))
		{
			m_SelectedBoxKind = BOX_KIND::TRANSFORM;
		}

		return;
	}

	if (!alias && Render_TravelEditor(*instance, *sequence))
	{
		return;
	}

	ImGui::SeparatorText("Motion");
	changed |= EditText("Motion Name", sequence->displayName);
	ImGui::TextDisabled("%s", instance->instanceId.c_str());
	changed |= ImGui::Checkbox("Enabled", &instance->enabled);

	if (!alias)
	{
		const bool worldAnchor = instance->anchorKind == "WORLD";
		ImGui::TextDisabled(
			"Creation Anchor: %s",
			instance->anchorKind == "BOSS"     ? "Boss / BODY Bone"
			: instance->anchorKind == "PLAYER" ? "Character"
											   : "Map");

		const bool boxPlacement = worldAnchor && m_CompositionPreviewPlacement && !m_CompositionOccurrenceId.empty();
		auto& editedPosition = boxPlacement ? m_CompositionPreviewPlacement->position : instance->position;
		const auto commitBoxPosition = [&]()
		{
			m_CompositionEditedPlacement = m_CompositionPreviewPlacement;
			m_CompositionPlacementDirty = true;
			m_Dirty = true;
			m_PreviewAtCharacter = false;
			m_PreviewDirty = m_PreviewActive;
			Seek(m_ClockMs);
			m_Status =
				"World box position updated. Save preserves this occurrence; shared Motion positions remain unchanged.";
		};
		const bool positionEdited = ImGui::DragFloat3(
			instance->anchorKind == "BOSS"     ? "Bone Offset"
			: instance->anchorKind == "PLAYER" ? "Character Offset"
			: boxPlacement                     ? "World Box Map Position"
											   : "Map Position",
			&editedPosition.x,
			.01f);

		// A WORLD edit is committed below through Mark_Dirty/Seek; counting it in
		// `changed` as well would Mark_Dirty twice and restart the preview twice.
		if (!worldAnchor)
		{
			changed |= positionEdited;
		}

		if (worldAnchor)
		{
			// Own line: SameLine after DragFloat3 clips the checkbox in the narrow Detail pane.
			if (ImGui::Checkbox("Preview at Character", &m_PreviewAtCharacter))
			{
				m_PreviewDirty = m_PreviewActive;

				if (m_PreviewActive)
				{
					Seek(m_ClockMs);
				}
			}

			// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					m_CompositionPreviewPlacement
						? "Preview near the character. Clear to return to the selected World box transform."
						: "Preview at the current character without changing the saved Map position. Clear to preview the authored position.");
			}

			if (m_PreviewAtCharacter)
			{
				ImGui::TextDisabled(
					"Preview at Character is on: the object follows the player, not this Map Position.");
			}

			if (positionEdited)
			{
				// An explicit Map edit chooses authored space over transient preview placement.
				// Mark_Dirty/Seek do not replace m_Document, so instance/sequence stay valid below.
				if (boxPlacement)
				{
					commitBoxPosition();
				}
				else
				{
					Use_AuthoredMapPreview();
					Mark_Dirty();
					Seek(m_ClockMs);
				}
			}
		}

		if (ImGui::Button("Use Current Character Position"))
		{
			if (instance->anchorKind == "PLAYER" || instance->anchorKind == "BOSS")
			{
				instance->position = {};
				changed = true;
			}
			else if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
			{
				if (level->Try_Get_AuthoringPreviewPlacement(editedPosition, m_Status))
				{
					if (boxPlacement)
					{
						commitBoxPosition();
					}
					else
					{
						Use_AuthoredMapPreview();
						Mark_Dirty();
						Seek(m_ClockMs);
					}
				}
			}
			else
			{
				m_Status = "Player placement requires the active KoukuSaydon arena.";
			}
		}
	}

	const bool supportsSurface = alias && instance->bindings.size() == 1u &&
								 instance->bindings.front().targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT;

	if (supportsSurface || instance->walkableSurface)
	{
		ImGui::SeparatorText("Walkable Surface");
		bool enabled = instance->walkableSurface.has_value();

		if (ImGui::Checkbox("Enable Circular Walking Surface", &enabled))
		{
			if (enabled)
			{
				instance->walkableSurface = WORLD_SEQUENCE_WALKABLE_SURFACE{};
			}
			else
			{
				instance->walkableSurface.reset();
			}

			changed = true;
		}

		if (instance->walkableSurface)
		{
			changed |= ImGui::DragFloat(
				"Surface Radius (local m)",
				&instance->walkableSurface->radiusM,
				.01f,
				.001f,
				1000.f,
				"%.4f",
				ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::DragFloat(
				"Surface Height (local m)",
				&instance->walkableSurface->localHeightM,
				.001f,
				-10000.f,
				10000.f,
				"%.6f",
				ImGuiSliderFlags_AlwaysClamp);
			ImGui::TextWrapped(
				"A horizontal circle centered on the placed model. Values use meters after model import scale; placement scale is applied automatically. Fixed position/scale and Y rotation only. Server Complete Play uses its visible lifetime; blocked ground stays blocked. Save, then publish the Map and Kouku gameplay data.");
		}
	}

	changed |= EditUInt("Start Delay (ms)", instance->startDelayMs, CWorldSequenceDocument::MAX_DURATION_MS);
	changed |= ImGui::DragFloat(
		"Playback Speed",
		&instance->playbackSpeed,
		.01f,
		.05f,
		8.f,
		"%.2f",
		ImGuiSliderFlags_AlwaysClamp);
	WORLD_OBJECT_TRAVEL_DRAFT currentTravel;
	string travelStatus;
	const bool savedTravel = !alias && ObjectTravel::Read(*sequence, false, currentTravel, travelStatus);
	uint32_t duration = sequence->durationMs;
	ImGui::BeginDisabled(savedTravel);

	if (EditUInt("Stage Duration (ms)", duration, CWorldSequenceDocument::MAX_DURATION_MS, 1))
	{
		(void)Resize_Stage(*sequence, duration);
	}

	if (!sequence->animationTracks.empty() && ImGui::Button("Fit Stage to Animation"))
	{
		uint32_t end = 0u;

		if (Animation_EndMs(*sequence, false, end))
		{
			(void)Resize_Stage(*sequence, end);
		}
	}

	ImGui::TextDisabled(
		"Animation, Effect and Collider times stay unchanged. Shortening refuses to cut authored content.");
	ImGui::EndDisabled();

	if (savedTravel)
	{
		ImGui::TextDisabled(
			"Edit Individual Lifetime above; this timeline also includes the last emission delay when needed.");
	}

	ImGui::BeginDisabled(alias || Preview_Group());
	int motionEnd = static_cast<int>(instance->motionEnd);

	if (ImGui::Combo("On Complete", &motionEnd, "Stop\0Hold Last Pose\0Loop\0Play Motion\0"))
	{
		instance->motionEnd = static_cast<WORLD_SEQUENCE_MOTION_END>(motionEnd);

		if (instance->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			instance->nextMotionId.clear();
		}

		if (instance->motionEnd != WORLD_SEQUENCE_MOTION_END::LOOP)
		{
			instance->loopFullPresentation = false;
		}

		changed = true;
	}

	ImGui::EndDisabled();
	ImGui::BeginDisabled(alias);

	if (ImGui::Checkbox("Loop Animation + Effects", &instance->loopFullPresentation))
	{
		if (instance->loopFullPresentation)
		{
			instance->motionEnd = WORLD_SEQUENCE_MOTION_END::LOOP;
			instance->nextMotionId.clear();
		}

		changed = true;
	}

	ImGui::EndDisabled();

	if (instance->loopFullPresentation)
	{
		ImGui::TextDisabled(
			"Whole cycle: %u ms. Restart after the last Effect tail.",
			instance->CycleSpanMs(*sequence));
	}

	if (Preview_Group())
	{
		ImGui::TextDisabled("Completion controls above apply to the selected member Motion.");
	}

	if (alias)
	{
		ImGui::TextDisabled("Placed Object motions use Stop.");
	}
	else if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
	{
		const auto* next = m_Document.Find_Instance(instance->nextMotionId);
		const auto* nextSequence = next ? m_Document.Find_Template(next->templateId) : nullptr;

		if (ImGui::BeginCombo("Next Motion", nextSequence ? nextSequence->displayName.c_str() : "Choose a Motion"))
		{
			for (const auto& id : StateIds(*resource))
			{
				const auto* candidate = m_Document.Find_Instance(id);
				const auto* candidateSequence = candidate ? m_Document.Find_Template(candidate->templateId) : nullptr;

				// 판단 5. candidateSequence의 멤버 objectMotion에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!candidateSequence || candidate->instanceId == instance->instanceId)
				{
					continue;
				}

				const bool compatible = candidate->enabled && sequence->objectMotion.count == 1u &&
										candidateSequence->objectMotion.count == 1u &&
										instance->bindings.size() == 1u && candidate->bindings.size() == 1u &&
										instance->bindings.front().slotId == candidate->bindings.front().slotId;

				ImGui::PushID(id.c_str());
				ImGui::BeginDisabled(!compatible);

				if (ImGui::Selectable(candidateSequence->displayName.c_str(), instance->nextMotionId == id))
				{
					instance->nextMotionId = id;
					changed = true;
				}

				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip(
						"%s%s",
						id.c_str(),
						compatible ? "" : "\nRequires an enabled Motion with Count 1 and the same object slot.");
				}

				ImGui::EndDisabled();
				ImGui::PopID();
			}

			ImGui::EndCombo();
		}

		ImGui::TextWrapped(
			"At Lifetime, continue the same object with this Motion. Each Motion in the link must use Count 1; links cannot form a cycle.");
	}
	else if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::HOLD)
	{
		ImGui::TextWrapped("Keep the final transform and animation pose after Lifetime.");
	}
	else if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP)
	{
		ImGui::TextWrapped("Repeat this Motion after Lifetime. This Loop is saved and also used by Play.");
	}
	else
	{
		ImGui::TextWrapped(
			"Standalone Play ends the object at Lifetime. A Motion applied by a Result stops at its final pose; the target WORLD cue keeps its original lifetime.");
	}

	int interpolation = sequence->interpolation == WORLD_SEQUENCE_INTERPOLATION::LINEAR ? 0 : 1;

	if (ImGui::Combo("Interpolation", &interpolation, "Linear\0Smooth Step\0"))
	{
		sequence->interpolation =
			interpolation == 0 ? WORLD_SEQUENCE_INTERPOLATION::LINEAR : WORLD_SEQUENCE_INTERPOLATION::SMOOTH_STEP;
		changed = true;
	}

	if (!alias && ImGui::CollapsingHeader("Physics / Motion / Emission", ImGuiTreeNodeFlags_DefaultOpen))
	{
		auto& motion = sequence->objectMotion;
		auto& origins = Emission_Origins(*sequence);
		WORLD_OBJECT_TRAVEL_DRAFT previousTravel;
		string travelReason;
		const bool preserveTravel = ObjectTravel::Read(*sequence, false, previousTravel, travelReason);
		const auto beforePhysics = preserveTravel ? *sequence : WORLD_SEQUENCE_TEMPLATE{};
		const auto beforeOrigins = preserveTravel ? origins : vector<uint32_t>{};
		const int beforeGroupCount = m_GroupCount;
		const uint32_t beforeDelay = motion.LastEmissionDelayMs();
		ImGui::TextWrapped(
			"Motion uses the Lifetime timeline and works without animation clips. Play or drag the ruler to preview, then Save.");
		ImGui::DragFloat(
			"Arc Height (m)",
			&m_VerticalArcHeight,
			.05f,
			.01f,
			100.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::Button("Apply Vertical Arc"))
		{
			const float seconds = sequence->durationMs * .001f;
			const float velocityY = 4.f * m_VerticalArcHeight / seconds;
			const float accelerationY = -8.f * m_VerticalArcHeight / (seconds * seconds);

			if (!std::isfinite(m_VerticalArcHeight) || m_VerticalArcHeight <= 0.f || !std::isfinite(velocityY) ||
				!std::isfinite(accelerationY) || std::abs(velocityY) > 100000.f || std::abs(accelerationY) > 100000.f)
			{
				m_Status =
					"Vertical arc is too fast for this Lifetime. Increase Lifetime or reduce Arc Height; motion preserved.";
			}
			else
			{
				motion.velocity = {0.f, velocityY, 0.f};
				motion.acceleration = {0.f, accelerationY, 0.f};
				motion.spreadDegrees = 0.f;
				changed = true;
				m_Status =
					"Vertical arc applied. Count and interval preserved. First emission returns at Lifetime. Effect-bearing motions give every emission a full Lifetime. Save to keep the motion.";
			}
		}

		ImGui::TextDisabled(
			"First emission: apex at %.0f ms; return at %u ms.",
			sequence->durationMs * .5f,
			sequence->durationMs);
		ImGui::TextWrapped(
			"Arc Height sets the physics offset above the Transform track. With Effect rows, every emission has a full Lifetime and its own Effect tail. Apply again after changing Lifetime. Velocity and Acceleration remain editable.");
		changed |= ImGui::DragFloat3("Velocity (m/s)", &motion.velocity.x, .05f);
		changed |= ImGui::DragFloat3("Acceleration (m/s2)", &motion.acceleration.x, .05f);
		changed |= ImGui::DragFloat3("Self Rotation (deg/s)", &motion.angularVelocityDegrees.x, .5f);
		changed |= ImGui::DragFloat3("Revolution (deg/s)", &motion.revolutionDegreesPerSecond.x, .5f);
		changed |= ImGui::DragFloat3("Revolution Offset (m)", &motion.revolutionOffset.x, .05f);
		auto& emissions = motion.emissions;
		ImGui::BeginDisabled(!emissions.empty());

		if (EditUInt("Count", motion.count, 128, 1))
		{
			origins.resize(motion.count, origins.empty() ? 0u : origins.back());
			m_GroupCount = static_cast<int>(motion.count);
			changed = true;
		}

		const uint32_t emissionDelayLimit =
			preserveTravel                   ? CWorldSequenceDocument::MAX_DURATION_MS - previousTravel.lifetimeMs
			: sequence->effectTracks.empty() ? sequence->durationMs - 1
											 : CWorldSequenceDocument::MAX_DURATION_MS - sequence->durationMs;
		const uint32_t maxInterval =
			motion.count > 1 ? emissionDelayLimit / (motion.count - 1) : CWorldSequenceDocument::MAX_DURATION_MS;

		if (motion.intervalMs > maxInterval)
		{
			motion.intervalMs = maxInterval;
			changed = true;
		}

		changed |= EditUInt("Creation Interval (ms)", motion.intervalMs, maxInterval);
		ImGui::BeginDisabled(!sequence->colliderTracks.empty());
		changed |= ImGui::DragFloat(
			sequence->effectTracks.empty() ? "Spread (deg)" : "Horizontal Spread (deg)",
			&motion.spreadDegrees,
			.5f,
			0.f,
			sequence->effectTracks.empty() ? 180.f : 360.f,
			"%.1f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();
		ImGui::EndDisabled();
		ImGui::BeginDisabled(!sequence->colliderTracks.empty());
		changed |= ImGui::DragFloat3(
			"Spawn Half Extents (m)",
			&motion.spawnHalfExtents.x,
			.05f,
			0.f,
			100000.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();

		if (!sequence->colliderTracks.empty())
		{
			ImGui::TextDisabled(
				"Collider Motion uses exact emission positions. Use Authored Emissions for multiple objects.");
		}

		ImGui::TextDisabled("Width / height / depth = twice these values. Set Y to 0 for a ground rectangle.");
		changed |= EditUInt("Seed", motion.seed, INT_MAX);
		ImGui::SeparatorText("Authored Emissions");
		ImGui::TextWrapped(
			"Rows replace the seeded spread. Each row replays this Motion's keys, physics and revolution from its own local offset, yaw and delay. Leave the list empty to keep Count / Creation Interval / Spread.");

		const uint32_t maxDelay = emissionDelayLimit;
		size_t removeRow = emissions.size(), duplicateRow = emissions.size();

		// 판단 6. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (!emissions.empty() &&
			ImGui::BeginTable(
				"AuthoredEmissions",
				7,
				ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 28.f);
			ImGui::TableSetupColumn("Offset X (m)");
			ImGui::TableSetupColumn("Offset Y (m)");
			ImGui::TableSetupColumn("Offset Z (m)");
			ImGui::TableSetupColumn("Yaw (deg)");
			ImGui::TableSetupColumn("Start Delay (ms)");
			ImGui::TableSetupColumn("##rowActions", ImGuiTableColumnFlags_WidthFixed, 84.f);
			ImGui::TableHeadersRow();

			for (size_t row = 0; row < emissions.size(); ++row)
			{
				auto& emission = emissions[row];
				ImGui::PushID(static_cast<int>(row));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::Text("%zu", row);
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				changed |= ImGui::DragFloat("##offsetX", &emission.positionOffset.x, .05f, -100000.f, 100000.f, "%.3f");
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				changed |= ImGui::DragFloat("##offsetY", &emission.positionOffset.y, .05f, -100000.f, 100000.f, "%.3f");
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				changed |= ImGui::DragFloat("##offsetZ", &emission.positionOffset.z, .05f, -100000.f, 100000.f, "%.3f");
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				changed |= ImGui::DragFloat("##yaw", &emission.yawDegrees, .5f, -36000.f, 36000.f, "%.1f");
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				changed |= EditUInt("##delay", emission.startDelayMs, static_cast<int>(maxDelay));
				ImGui::TableNextColumn();

				// 판단 6-1. ‘Dup’에 선택 입력이 들어온 프레임에만 duplicateRow에 row 값을 저장한다.
				if (ImGui::SmallButton("Dup"))
				{
					duplicateRow = row;
				}

				ImGui::SameLine();

				if (ImGui::SmallButton("Del"))
				{
					removeRow = row;
				}

				ImGui::PopID();
			}

			ImGui::EndTable();
		}

		if (duplicateRow < emissions.size() && emissions.size() < 128u)
		{
			emissions.insert(emissions.begin() + duplicateRow + 1, emissions[duplicateRow]);
			origins.insert(origins.begin() + duplicateRow + 1, origins[duplicateRow]);
			m_GroupCount = static_cast<int>(emissions.size());
			changed = true;
		}

		if (removeRow < emissions.size())
		{
			if (emissions.size() == 1u)
			{
				m_Status = "Keep at least one row; use Clear Emissions to return to one emitter.";
			}
			else
			{
				emissions.erase(emissions.begin() + removeRow);
				origins.erase(origins.begin() + removeRow);
				m_GroupCount = static_cast<int>(emissions.size());
				changed = true;
			}
		}

		ImGui::BeginDisabled(emissions.size() >= 128u);

		if (ImGui::Button("Add Emission"))
		{
			WORLD_SEQUENCE_OBJECT_EMISSION emission;

			// 판단 7. emissions에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!emissions.empty())
			{
				emission = emissions.back();
			}

			if (emissions.empty())
			{
				// Keep the existing single emitter as row zero before adding its copy.
				emissions.push_back(emission);
				origins.resize(1u, 0u);
			}

			emissions.push_back(emission);
			origins.push_back(origins.back());
			m_GroupCount = static_cast<int>(emissions.size());
			changed = true;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(emissions.empty());

		if (ImGui::Button("Clear Emissions"))
		{
			emissions.clear();
			origins.resize(1u);
			motion.count = 1u;
			m_GroupCount = 1;
			motion.intervalMs = 0u;
			motion.spreadDegrees = 0.f;
			changed = true;
		}

		ImGui::EndDisabled();
		ImGui::SeparatorText("Group Layout");
		ImGui::DragInt("Group count", &m_GroupCount, 1.f, 1, 128, "%d", ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::Button("Resize Group"))
		{
			if (emissions.empty())
			{
				emissions.resize(motion.count);

				for (uint32_t index = 0; index < motion.count; ++index)
				{
					emissions[index].startDelayMs = index * motion.intervalMs;
				}
			}

			const auto last = emissions.back();
			emissions.resize(static_cast<size_t>(m_GroupCount), last);
			origins.resize(emissions.size(), origins.back());
			changed = true;
		}

		ImGui::DragFloat3(
			"Step offset (m)",
			&m_EmissionStep.x,
			.05f,
			-100000.f,
			100000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		EditUInt("Step delay (ms)", m_EmissionDelayStepMs, static_cast<int>(maxDelay));
		ImGui::BeginDisabled(emissions.empty());

		if (ImGui::Button("Arrange Line"))
		{
			auto staged = emissions;
			const auto first = staged.front();
			bool valid = true;

			for (size_t index = 0; index < staged.size(); ++index)
			{
				auto& row = staged[index];
				row.positionOffset = {
					first.positionOffset.x + m_EmissionStep.x * index,
					first.positionOffset.y + m_EmissionStep.y * index,
					first.positionOffset.z + m_EmissionStep.z * index};

				const uint64_t delay = uint64_t(first.startDelayMs) + uint64_t(m_EmissionDelayStepMs) * index;
				valid = valid && delay <= maxDelay && std::isfinite(row.positionOffset.x) &&
						std::isfinite(row.positionOffset.y) && std::isfinite(row.positionOffset.z) &&
						std::abs(row.positionOffset.x) <= 100000.f && std::abs(row.positionOffset.y) <= 100000.f &&
						std::abs(row.positionOffset.z) <= 100000.f;
				row.startDelayMs = static_cast<uint32_t>(delay);
			}

			if (valid)
			{
				emissions = std::move(staged);
				changed = true;
			}
			else
			{
				m_Status = "Line layout exceeds the Motion lifetime or position limits. Rows preserved.";
			}
		}

		ImGui::DragFloat3(
			"Spacing multiplier",
			&m_SpacingMultiplier.x,
			.01f,
			.001f,
			1000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::Button("Scale Group Spacing"))
		{
			auto staged = emissions;
			bool valid = true;

			for (auto& row : staged)
			{
				row.positionOffset.x *= m_SpacingMultiplier.x;
				row.positionOffset.y *= m_SpacingMultiplier.y;
				row.positionOffset.z *= m_SpacingMultiplier.z;
				valid = valid && std::isfinite(row.positionOffset.x) && std::isfinite(row.positionOffset.y) &&
						std::isfinite(row.positionOffset.z) && std::abs(row.positionOffset.x) <= 100000.f &&
						std::abs(row.positionOffset.y) <= 100000.f && std::abs(row.positionOffset.z) <= 100000.f;
			}

			const float3_t orbit{
				motion.revolutionOffset.x * m_SpacingMultiplier.x,
				motion.revolutionOffset.y * m_SpacingMultiplier.y,
				motion.revolutionOffset.z * m_SpacingMultiplier.z};

			valid = valid && std::isfinite(orbit.x) && std::isfinite(orbit.y) && std::isfinite(orbit.z) &&
					std::abs(orbit.x) <= 100000.f && std::abs(orbit.y) <= 100000.f && std::abs(orbit.z) <= 100000.f;

			if (valid)
			{
				emissions = std::move(staged);
				motion.revolutionOffset = orbit;
				changed = true;
			}
			else
			{
				m_Status = "Spacing exceeds the Motion limits. Rows preserved.";
			}
		}

		ImGui::EndDisabled();
		ImGui::SeparatorText("Circular Spacing");

		const float currentRadius = std::hypot(motion.revolutionOffset.x, motion.revolutionOffset.z);
		const auto* savedSequence = m_SavedDocument.Find_Template(sequence->sequenceId);
		const float savedRadius = savedSequence ? std::hypot(
													  savedSequence->objectMotion.revolutionOffset.x,
													  savedSequence->objectMotion.revolutionOffset.z)
												: 0.f;
		const bool hasSavedRadius = savedSequence && std::isfinite(savedRadius) && savedRadius > .000001f;
		float radius = currentRadius;
		const auto editMetres = [](const char* label, float& value)
		{
			bool edited = ImGui::DragFloat(label, &value, .05f, 0.f, 0.f, "%.3f");
			ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);

			if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0.f)
			{
				value += ImGui::GetIO().MouseWheel * .05f;
				edited = true;
			}

			return edited;
		};
		bool radiusChanged = editMetres("Orbit Radius (m)", radius);
		ImGui::BeginDisabled(!hasSavedRadius);
		float offsetFromSaved = radius - savedRadius;

		if (editMetres("Radial Offset from Saved (m)", offsetFromSaved))
		{
			radius = savedRadius + offsetFromSaved;
			radiusChanged = true;
		}

		if (ImGui::Button("Restore Saved Radius"))
		{
			radius = savedRadius;
			radiusChanged = true;
		}

		ImGui::EndDisabled();

		if (hasSavedRadius)
		{
			ImGui::TextDisabled("Saved radius: %.3f m | Current radius: %.3f m", savedRadius, currentRadius);
		}

		if (instance->anchorKind == "WORLD")
		{
			ImGui::TextDisabled(
				"Motion center (Map Position): (%.3f, %.3f, %.3f) m",
				instance->position.x,
				instance->position.y,
				instance->position.z);
		}

		ImGui::TextWrapped(
			"For a ring, radius is the distance from the Motion center to each object pivot. Larger moves outward. Offset is measured from the last Save / Reload, not added repeatedly.");
		ImGui::TextWrapped(
			"Drag or hover and scroll to update the runtime preview immediately (0.05 m per wheel step). Preview at Character uses that preview center. Save keeps the edit. Model size and rotation speed stay unchanged.");

		if (radiusChanged)
		{
			auto candidate = m_Document;
			auto* target = candidate.Find_Template(sequence->sequenceId);
			WORLD_SEQUENCE_OBJECT_MOTION shifted;
			string reason;

			if (!target || !ObjectTravel::ApplyRadialOffset(motion, radius - currentRadius, shifted, reason))
			{
				m_Status = "Radius edit refused: " + reason;
			}
			else
			{
				target->objectMotion = std::move(shifted);

				if (!candidate.Validate(m_MapTargets, m_DeployTargets, reason))
				{
					m_Status = "Radius edit refused: " + reason + " Existing draft preserved.";
				}
				else
				{
					m_Document = std::move(candidate);
					Mark_Dirty();
					// Seek starts a preview even when the user has not pressed Play.
					// An active preview keeps its clock and Play/Pause state.
					Seek(m_ClockMs);

					if (m_PreviewActive && !m_PreviewDirty)
					{
						m_Status = "Radius updated in the runtime preview. Save keeps this Motion's circular spacing.";
					}

					return;
				}
			}
		}

		ImGui::TextWrapped(
			"Count and delay edits keep linked Collider/Logic rows together when you Save. All boxes using this Motion are updated; unsaved Composition edits are preserved.");
		ImGui::SetNextItemWidth(110.f);
		ImGui::DragInt("Ring Count", &m_RingCount, 1.f, 1, 128, "%d", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(110.f);
		ImGui::DragFloat(
			"Ring Start (deg)",
			&m_RingStartDegrees,
			.5f,
			-360.f,
			360.f,
			"%.1f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::SameLine();

		if (ImGui::Button("Distribute on Ring"))
		{
			/* A row's yaw also turns Revolution Offset, so a row at phase p rides
               R(p)*o and an offset of R(p)*o puts every row on one circle centred
               on the saved position itself. */
			const vector_t orbitOffset = XMLoadFloat3(&motion.revolutionOffset);
			origins.resize(static_cast<size_t>(m_RingCount), origins.empty() ? 0u : origins.back());
			m_GroupCount = m_RingCount;
			emissions.clear();

			for (int index = 0; index < m_RingCount; ++index)
			{
				WORLD_SEQUENCE_OBJECT_EMISSION emission;
				emission.yawDegrees =
					m_RingStartDegrees + 360.f * static_cast<float>(index) / static_cast<float>(m_RingCount);
				XMStoreFloat3(
					&emission.positionOffset,
					XMVector3TransformNormal(orbitOffset, XMMatrixRotationY(XMConvertToRadians(emission.yawDegrees))));
				emissions.push_back(emission);
			}

			changed = true;
		}

		ImGui::TextDisabled(
			"Ring rows circle the saved position at this Motion's Revolution Offset radius; use Revolution (deg/s) for the orbit speed.");

		if (!emissions.empty())
		{
			motion.count = static_cast<uint32_t>(emissions.size());
			motion.intervalMs = 0u;
			motion.spreadDegrees = 0.f;
		}

		if (preserveTravel && beforeDelay != motion.LastEmissionDelayMs())
		{
			auto candidate = m_Document;
			auto* edited = candidate.Find_Template(sequence->sequenceId);
			WORLD_SEQUENCE_TEMPLATE rebuilt;

			if (!ObjectTravel::Build(*edited, previousTravel, rebuilt, travelReason))
			{
				*sequence = beforePhysics;
				origins = beforeOrigins;
				m_GroupCount = beforeGroupCount;
				m_Status = "Emission edit refused: " + travelReason + " Existing Travel preserved.";
			}
			else
			{
				*edited = std::move(rebuilt);

				if (!candidate.Validate(m_MapTargets, m_DeployTargets, travelReason))
				{
					*sequence = beforePhysics;
					origins = beforeOrigins;
					m_GroupCount = beforeGroupCount;
					m_Status = "Emission edit refused: " + travelReason + " Existing Travel preserved.";
				}
				else
				{
					*sequence = std::move(*edited);
					m_Status = "Emission timing updated; every blade keeps its Individual Lifetime.";
					changed = true;
				}
			}
		}
	}

	if (changed)
	{
		Mark_Dirty();
	}

	if (!alias)
	{
		Render_ColliderRows(*sequence);
	}

	if (!alias)
	{
		Render_EffectRows(*sequence);
	}

	ImGui::SeparatorText("Selected Key");
	Render_KeyEditor(*sequence);
}

// 화면의 “Reset Travel Inputs” 항목의 입력 분기에서 m_TravelDraft.reset를 호출해 편집 명령을 적용한다.
bool CWorldObjectTool::Render_TravelEditor(WORLD_SEQUENCE_INSTANCE& instance, WORLD_SEQUENCE_TEMPLATE& sequence)
{
	if (!ImGui::CollapsingHeader("Travel / Individual Lifetime", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return false;
	}

	if (!m_TravelDraft || m_TravelDraft->instanceId != instance.instanceId ||
		m_TravelDraft->sourceRevision != m_Document.Get_Revision())
	{
		auto draft = std::make_shared<WORLD_OBJECT_TRAVEL_DRAFT>();
		string reason;

		if (!ObjectTravel::Read(sequence, false, *draft, reason) && !ObjectTravel::Read(sequence, true, *draft, reason))
		{
			ImGui::TextWrapped(
				"%s",
				reason.empty() ? "Use Advanced keys for this Motion; its existing curve is preserved."
							   : reason.c_str());
			return false;
		}

		draft->instanceId = instance.instanceId;
		draft->sourceRevision = m_Document.Get_Revision();
		m_TravelDraft = std::move(draft);
	}

	auto& edit = *m_TravelDraft;
	ImGui::TextWrapped(
		"Each emitted object uses this local path after its own delay. Row Yaw and the Composition box transform place the path in the world.");
	ImGui::DragFloat3("Travel Start (local m)", &edit.start.x, .05f);
	ImGui::DragFloat3("Travel End (local m)", &edit.end.x, .05f);
	float distance = ObjectTravel::Distance(edit.start, edit.end);
	const auto delta = XMLoadFloat3(&edit.end) - XMLoadFloat3(&edit.start);
	float3_t direction{};

	if (distance > .000001f)
	{
		XMStoreFloat3(&direction, delta / distance);
	}

	float heading[2] = {
		XMConvertToDegrees(std::atan2(direction.x, direction.z)),
		XMConvertToDegrees(std::asin((std::clamp)(direction.y, -1.f, 1.f)))};
	bool redirect = ImGui::DragFloat2("Direction Yaw / Pitch (deg)", heading, .5f);
	redirect |=
		ImGui::DragFloat("Travel Distance (m)", &distance, .05f, 0.f, 100000.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);

	if (redirect && std::isfinite(distance) && std::isfinite(heading[0]) && std::isfinite(heading[1]))
	{
		const float yaw = XMConvertToRadians(heading[0]),
					pitch = XMConvertToRadians((std::clamp)(heading[1], -90.f, 90.f));

		edit.end = {
			edit.start.x + distance * std::sin(yaw) * std::cos(pitch),
			edit.start.y + distance * std::sin(pitch),
			edit.start.z + distance * std::cos(yaw) * std::cos(pitch)};
	}

	ImGui::DragFloat("Travel Speed (m/s)", &edit.speed, .05f, .000001f, 100000.f, "%.6f", ImGuiSliderFlags_AlwaysClamp);
	EditUInt("Individual Lifetime (ms)", edit.lifetimeMs, CWorldSequenceDocument::MAX_DURATION_MS, 1);
	int endpoint = edit.despawnAtEndpoint ? 1 : 0;

	// 판단 1. ‘At Endpoint’의 값이 실제로 바뀐 경우에만 edit.despawnAtEndpoint에 endpoint==1 값을 저장한다.
	if (ImGui::Combo("At Endpoint", &endpoint, "Hold until Lifetime\0Despawn on Arrival\0"))
	{
		edit.despawnAtEndpoint = endpoint == 1;
	}

	ImGui::DragFloat3("Initial Base Facing (deg)", &edit.initialFacing.x, .25f);
	ImGui::DragFloat3("Final Base Facing (deg)", &edit.finalFacing.x, .25f);
	ImGui::TextDisabled("Base Facing axes: pitch (X), yaw (Y), roll (Z).");
	uint32_t arrival = 0u;
	string reason;
	const bool valid = ObjectTravel::Arrival(edit, arrival, reason);

	if (valid)
	{
		ImGui::TextDisabled(
			"Arrival: %u ms | Distance: %.3f m | Effective speed: %.3f m/s",
			arrival,
			ObjectTravel::Distance(edit.start, edit.end),
			ObjectTravel::Distance(edit.start, edit.end) / (arrival * .001f));
	}
	else
	{
		ImGui::TextWrapped("%s", reason.c_str());
	}

	ImGui::TextDisabled(
		"Last emission delay: %u ms | Complete object cycle: %llu ms",
		sequence.objectMotion.LastEmissionDelayMs(),
		static_cast<unsigned long long>(uint64_t(edit.lifetimeMs) + sequence.objectMotion.LastEmissionDelayMs()));
	ImGui::TextWrapped(
		"Base Facing preserves the model orientation separately from Self Rotation below. Self Rotation continues while the object is visible; Hold stops its movement. Travel saves a one-cycle Stop Motion. Repeat the whole cycle with Composition Parent Repeat.");

	if (edit.conversion)
	{
		ImGui::TextWrapped(
			"Convert replaces constant velocity with straight Transform keys, preserving pose, scale, self rotation and emission rows. All emissions receive the displayed Individual Lifetime.");
	}

	ImGui::BeginDisabled(!valid);

	const bool apply = ImGui::Button(edit.conversion ? "Convert to Travel" : "Apply Travel");
	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Reset Travel Inputs"))
	{
		m_TravelDraft.reset();
		return false;
	}

	if (!apply)
	{
		return false;
	}

	auto candidate = m_Document;
	auto* target = candidate.Find_Template(sequence.sequenceId);
	auto* targetInstance = candidate.Find_Instance(instance.instanceId);
	WORLD_SEQUENCE_TEMPLATE generated;

	// 판단 2. candidate.Validate도 reason를 사용하므로 먼저 Build의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!target || !targetInstance || !ObjectTravel::Build(sequence, edit, generated, reason))
	{
		m_Status = "Travel refused: " + reason + " Existing draft preserved.";
		return false;
	}

	*target = std::move(generated);
	targetInstance->motionEnd = WORLD_SEQUENCE_MOTION_END::STOP;
	targetInstance->nextMotionId.clear();

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, reason))
	{
		m_Status = "Travel refused: " + reason + " Existing draft preserved.";
		return false;
	}

	m_Document = std::move(candidate);
	m_TravelDraft.reset();
	m_SelectedKey = 0u;
	Mark_Dirty();
	m_Status =
		"Travel keys saved in the current draft. Each emission ends at its own Lifetime. Save stores the Motion; Composition Parent Repeat controls complete cycles.";

	return true;
}

// false 값을 m_PreviewAtCharacter에 기록한다. m_CompositionPreviewPlacement에 reset를 전달한다.
void CWorldObjectTool::Use_AuthoredMapPreview()
{
	m_PreviewAtCharacter = false;
	m_CompositionPreviewPlacement.reset();
	m_CompositionPreviewObjectId.clear();
}

// “Parent Map Position” 편집 컨트롤을 position.x에 연결해 입력값이 바뀐 프레임에 반영한다.
bool CWorldObjectTool::Render_MapAnchor(const WORLD_SEQUENCE_OBJECT_RESOURCE& resource)
{
	if (!resource.sequenceInstanceId.empty() || (m_CompositionPreviewPlacement && !m_CompositionOccurrenceId.empty()))
	{
		return false;
	}

	vector<string> ids;
	float3_t center{};

	// 판단 1. ids에 넣을 값은 StateIds(resource)의 각 항목에서 가져온다.
	for (const auto& id : StateIds(resource))
	{
		if (const auto* motion = m_Document.Find_Instance(id); motion && motion->anchorKind == "WORLD")
		{
			ids.push_back(id);
			center.x += motion->position.x;
			center.y += motion->position.y;
			center.z += motion->position.z;
		}
	}

	// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (ids.empty())
	{
		return false;
	}

	const float count = static_cast<float>(ids.size());
	center.x /= count;
	center.y /= count;
	center.z /= count;

	auto position = center;
	ImGui::SeparatorText("Map Anchor / All Connected Motions");
	bool edited = ImGui::DragFloat3("Parent Map Position", &position.x, .01f);

	if (ImGui::Button("Move Parent to Character"))
	{
		if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
		{
			edited = level->Try_Get_AuthoringPreviewPlacement(position, m_Status);
		}
		else
		{
			m_Status = "Player placement requires the active KoukuSaydon arena.";
		}
	}

	ImGui::TextWrapped(
		"Moves every connected Map Motion by the same delta, including Y. Motion paths, emission spacing and individual effects stay relative to this anchor.");

	if (!edited)
	{
		return false;
	}

	auto candidate = m_Document;

	for (const auto& id : ids)
	{
		auto* motion = candidate.Find_Instance(id);
		motion->position.x += position.x - center.x;
		motion->position.y += position.y - center.y;
		motion->position.z += position.z - center.z;
	}

	string status;

	if (!candidate.Validate(m_MapTargets, m_DeployTargets, status))
	{
		m_Status = "Map anchor refused: " + status + ". Existing draft preserved.";
		return false;
	}

	m_Document = std::move(candidate);
	Use_AuthoredMapPreview();
	Mark_Dirty();
	Seek(m_ClockMs);
	m_Status = "Moved all connected Map Motions. Preview now uses the authored Map Position.";

	return true;
}

// 화면의 “Clear Diffuse Override” 항목의 입력 분기에서 resource.diffuseTextureAssetId.clear를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_ObjectDetail(WORLD_SEQUENCE_OBJECT_RESOURCE& resource)
{
	ImGui::SeparatorText("Object / Shared Resources");
	bool changed = EditText("Object Name", resource.displayName);
	ImGui::TextDisabled("%s", resource.objectId.c_str());

	const bool alias = !resource.sequenceInstanceId.empty();
	int resourceAnchor = resource.anchorKind == "BOSS" ? 2 : resource.anchorKind == "PLAYER" ? 1 : 0;
	ImGui::BeginDisabled(alias);

	// 판단 1. ‘Anchor Type’의 값이 실제로 바뀐 경우에만 Change_ResourceAnchor을 호출한다.
	if (ImGui::Combo("Anchor Type", &resourceAnchor, "Map\0Character\0Boss\0"))
	{
		Change_ResourceAnchor(resource, resourceAnchor == 2 ? "BOSS" : resourceAnchor == 1 ? "PLAYER" : "WORLD");
	}

	ImGui::EndDisabled();

	if (resource.anchorKind == "BOSS")
	{
		static constexpr const char* actorIds[] = {
			"BOSS_KOUKUSAYDON_G1_KOUKU",
			"BOSS_KOUKUSAYDON_G1_SAYDON",
			"BOSS_KOUKUSAYDON_G2_KOUKU",
			"BOSS_KOUKUSAYDON_G2_BIG_SAYDON",
			"BOSS_KOUKUSAYDON_G3_SAYDON"};
		static constexpr const char* actorLabels[] =
			{"Kouku / Gate 1", "Saydon / Gate 1", "Kouku / Gate 2", "Big Saydon / Gate 2", "Saydon / Gate 3"};
		const char* selected =
			resource.anchorBossArchetypeId.empty() ? "Choose Boss" : resource.anchorBossArchetypeId.c_str();

		for (size_t i = 0u; i < std::size(actorIds); ++i)
		{
			if (resource.anchorBossArchetypeId == actorIds[i])
			{
				selected = actorLabels[i];
			}
		}

		if (ImGui::BeginCombo("Boss Actor", selected))
		{
			for (size_t i = 0u; i < std::size(actorIds); ++i)
			{
				if (ImGui::Selectable(actorLabels[i], resource.anchorBossArchetypeId == actorIds[i]))
				{
					resource.anchorBossArchetypeId = actorIds[i];
					changed = true;
				}
			}

			ImGui::EndCombo();
		}

		changed |= EditText("Boss Archetype ID", resource.anchorBossArchetypeId);
		changed |= EditText("BODY Bone", resource.anchorBone);
		ImGui::TextWrapped(
			"Follows the named BODY bone every frame. Empty bone uses the boss root. Hand props use b_wp_1 or b_wp_2. Transform keys edit the local grip offset and rotation.");
	}

	if (alias)
	{
		ImGui::TextDisabled("Placed objects keep their Map anchor.");
	}

	if (alias)
	{
		ImGui::TextWrapped(
			"Placed object sequence: %s. This editor updates its existing tracks and bindings.",
			resource.sequenceInstanceId.c_str());
	}
	else
	{
		ImGui::TextWrapped(
			"Model: %s",
			resource.modelAssetId.empty() ? "Choose a WModel in Physical Resources" : resource.modelAssetId.c_str());

		if (m_MaterialSourceObjectId != resource.objectId)
		{
			m_MaterialSourceObjectId = resource.objectId;
			m_MaterialSourceCandidate = resource.materialSourceModelAssetId;
			m_MaterialSourceStatus.clear();
		}

		EditText("Material Source Model", m_MaterialSourceCandidate, 512);
		ImGui::TextWrapped(
			"For an extracted or baked variant, enter the original catalog model path. This preserves its own textures, surface values and reflection inputs. Empty uses this model's own materials.");
		ImGui::BeginDisabled(resource.modelAssetId.empty());

		if (ImGui::SmallButton("Apply Material Source"))
		{
			Engine::MODEL_ASSET_LOAD_DESC load;

			if (CActorCatalog::Build_DerivedModelLoadDescription(
					resource.modelAssetId,
					m_MaterialSourceCandidate,
					load,
					m_MaterialSourceStatus))
			{
				resource.materialSourceModelAssetId = m_MaterialSourceCandidate;
				m_MaterialSourceStatus =
					load.materialOverrides.empty()
						? "Using embedded model materials. No source catalog override is registered."
						: "Original catalog materials applied: " + std::to_string(load.materialOverrides.size()) +
							  " slots. Save to keep this binding.";
				changed = true;
			}
			else
			{
				m_MaterialSourceStatus += ". Existing material binding preserved.";
			}
		}

		ImGui::EndDisabled();

		if (!m_MaterialSourceStatus.empty())
		{
			ImGui::TextWrapped("%s", m_MaterialSourceStatus.c_str());
		}
		else
		{
			ImGui::TextWrapped(
				"Current material source: %s",
				resource.materialSourceModelAssetId.empty() ? "Own model / embedded materials"
															: resource.materialSourceModelAssetId.c_str());
		}

		ImGui::TextWrapped(
			"Diffuse: %s",
			resource.diffuseTextureAssetId.empty() ? "Embedded model material"
												   : resource.diffuseTextureAssetId.c_str());

		if (!resource.diffuseTextureAssetId.empty() && ImGui::SmallButton("Clear Diffuse Override"))
		{
			resource.diffuseTextureAssetId.clear();
			changed = true;
		}

		changed |= ImGui::DragFloat(
			"Model Import Scale",
			&resource.modelPreScale,
			.001f,
			.000001f,
			1000.f,
			"%.6f",
			ImGuiSliderFlags_AlwaysClamp);
		changed |= ImGui::DragFloat3(
			"Object Scale",
			&resource.scale.x,
			.01f,
			.001f,
			1000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		changed |= ImGui::Checkbox("Animated Model", &resource.animated);
		ImGui::SeparatorText("Combat Body / Lifetime");
		bool combat = resource.combatBody.has_value();
		ImGui::BeginDisabled(resource.anchorKind != "WORLD");

		if (ImGui::Checkbox("Destructible Object", &combat))
		{
			if (combat)
			{
				resource.combatBody = WORLD_SEQUENCE_COMBAT_BODY{};
			}
			else
			{
				resource.combatBody.reset();
			}

			changed = true;
		}

		ImGui::EndDisabled();

		if (resource.combatBody)
		{
			auto& body = *resource.combatBody;
			changed |= EditUInt("Object Max HP", body.maxHp, 1000000000u, 1u);
			int bodyShape = body.shape == "ELLIPSOID" ? 1 : 0;

			if (ImGui::Combo("Body Shape", &bodyShape, "Box\0Ellipsoid\0"))
			{
				body.shape = bodyShape == 1 ? "ELLIPSOID" : "BOX";
				changed = true;
			}

			changed |= ImGui::DragFloat3(
				"Body Center (local m)",
				&body.localCenterM.x,
				.01f,
				-100000.f,
				100000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::DragFloat3(
				body.shape == "ELLIPSOID" ? "Body Semiaxes (local m)" : "Body Half Extents (local m)",
				&body.halfExtentsM.x,
				.01f,
				.001f,
				1000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			ImGui::TextWrapped(
				"Survives until Server HP reaches zero. Body uses metres after Model Import Scale; Object and placement scales apply afterward. Save and publish to apply combat changes.");
		}
	}

	if (changed)
	{
		Mark_Dirty();
	}

	if (Render_MapAnchor(resource))
	{
		return;
	}

	if (!alias)
	{
		const auto* initial = m_Document.Find_Instance(resource.defaultMotionInstanceId);
		const auto* initialSequence = initial ? m_Document.Find_Template(initial->templateId) : nullptr;

		if (initialSequence && !initialSequence->tracks.empty() && !initialSequence->tracks.front().keys.empty())
		{
			const auto& first = initialSequence->tracks.front().keys.front();
			auto position = first.positionOffset;
			auto rotation = QuaternionEuler(first.rotationQuaternion);
			ImGui::SeparatorText("Object Transform / All Motion Keys");
			bool transformChanged = ImGui::DragFloat3("Object Position (m)", &position.x, .01f);
			transformChanged |= ImGui::DragFloat3("Object Rotation (deg)", &rotation.x, .25f);
			ImGui::TextWrapped(
				"Position and Rotation adjust every connected Motion key relative to its current pose. Object Scale above applies to all Motions. Use a child Motion for individual keys.");

			if (transformChanged)
			{
				auto candidate = m_Document;
				const auto translationDelta = XMLoadFloat3(&position) - XMLoadFloat3(&first.positionOffset);
				const auto rotationDelta =
					XMMatrixTranspose(XMMatrixRotationQuaternion(XMLoadFloat4(&first.rotationQuaternion))) *
					XMMatrixRotationRollPitchYaw(
						XMConvertToRadians(rotation.x),
						XMConvertToRadians(rotation.y),
						XMConvertToRadians(rotation.z));
				vector<string> editedTemplates;

				// 판단 2. editedTemplates에 넣을 값은 StateIds(resource)의 각 항목에서 가져온다.
				for (const auto& id : StateIds(resource))
				{
					const auto* motion = candidate.Find_Instance(id);
					auto* sequence = motion ? candidate.Find_Template(motion->templateId) : nullptr;

					// 판단 2-1. sequence의 멤버 sequenceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (!sequence || std::find(editedTemplates.begin(), editedTemplates.end(), sequence->sequenceId) !=
										 editedTemplates.end())
					{
						continue;
					}

					// Shared templates cannot be rewritten on behalf of a different Object.
					for (const auto& other : candidate.Get_Instances())
					{
						if (other.templateId == sequence->sequenceId)
						{
							for (const auto& binding : other.bindings)
							{
								if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
									binding.targetId != resource.objectId)
								{
									m_Status =
										"This Motion template is shared with another target. Edit its keys separately; Object transform was preserved.";
									return;
								}
							}
						}
					}

					for (auto& track : sequence->tracks)
					{
						for (auto& key : track.keys)
						{
							XMStoreFloat3(&key.positionOffset, XMLoadFloat3(&key.positionOffset) + translationDelta);
							XMStoreFloat4(
								&key.rotationQuaternion,
								XMQuaternionNormalize(XMQuaternionRotationMatrix(
									XMMatrixRotationQuaternion(XMLoadFloat4(&key.rotationQuaternion)) *
									rotationDelta)));
						}
					}

					editedTemplates.push_back(sequence->sequenceId);
				}

				string status;

				if (!candidate.Validate(m_MapTargets, m_DeployTargets, status))
				{
					m_Status = "Object transform refused: " + status + ". Existing draft preserved.";
					return;
				}

				m_Document = std::move(candidate);
				Mark_Dirty();
				m_Status = "Updated the Object transform in every connected Motion. Save preserves these keys.";
				return;
			}
		}
		else
		{
			ImGui::TextDisabled("Choose a Default Motion to edit Object Position and Rotation here.");
		}
	}

	ImGui::SeparatorText("Connected Motions");

	const auto motions = StateIds(resource);
	const auto* defaultMotion = m_Document.Find_Instance(resource.defaultMotionInstanceId);
	const auto* defaultSequence = defaultMotion ? m_Document.Find_Template(defaultMotion->templateId) : nullptr;
	const char* defaultLabel =
		defaultSequence ? defaultSequence->displayName.c_str() : "None - choose a Default Motion";

	if (ImGui::BeginCombo("Default Motion", defaultLabel))
	{
		if (ImGui::Selectable("None", resource.defaultMotionInstanceId.empty()))
		{
			resource.defaultMotionInstanceId.clear();
			Mark_Dirty();
		}

		for (const auto& id : motions)
		{
			const auto* instance = m_Document.Find_Instance(id);
			const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;
			ImGui::PushID(id.c_str());
			ImGui::BeginDisabled(!instance || !instance->enabled || !sequence);

			if (ImGui::Selectable(
					sequence ? sequence->displayName.c_str() : id.c_str(),
					resource.defaultMotionInstanceId == id))
			{
				resource.defaultMotionInstanceId = id;
				Mark_Dirty();
			}

			ImGui::EndDisabled();
			ImGui::PopID();
		}

		ImGui::EndCombo();
	}

	ImGui::BeginDisabled(!defaultMotion || !defaultMotion->enabled || !defaultSequence);

	if (ImGui::Button("Edit Default Motion"))
	{
		Select_State(resource.defaultMotionInstanceId);
		return;
	}

	ImGui::EndDisabled();

	if (defaultSequence)
	{
		ImGui::TextDisabled(
			"Default: %s | %u ms | %s",
			defaultSequence->displayName.c_str(),
			defaultSequence->durationMs,
			MotionEndLabel(defaultMotion->motionEnd));
	}

	if (!defaultMotion || !defaultMotion->enabled)
	{
		ImGui::TextWrapped("Choose an enabled Default Motion to Append or Preview this Object.");
	}

	ImGui::BeginDisabled(!Preview_Instance());

	if (ImGui::Button("Preview Default"))
	{
		Stop_Preview();
		m_ClockMs = 0.f;
		Play_Preview();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Stop Preview"))
	{
		Stop_Preview();
		m_ClockMs = 0.f;
	}

	if (motions.empty())
	{
		ImGui::TextDisabled("No motions yet.");
	}

	for (const auto& id : motions)
	{
		const auto* instance = m_Document.Find_Instance(id);
		const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;
		ImGui::PushID(id.c_str());

		if (ImGui::Selectable(sequence ? sequence->displayName.c_str() : id.c_str()))
		{
			Select_State(id);
			ImGui::PopID();
			return;
		}

		// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", id.c_str());
		}

		if (sequence && instance)
		{
			ImGui::TextDisabled(
				"%zu clips | %u ms | %s",
				sequence->animationTracks.size(),
				sequence->durationMs,
				MotionEndLabel(instance->motionEnd));

			if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
			{
				const auto* next = m_Document.Find_Instance(instance->nextMotionId);
				const auto* nextSequence = next ? m_Document.Find_Template(next->templateId) : nullptr;
				ImGui::TextDisabled("  Next: %s", nextSequence ? nextSequence->displayName.c_str() : "Choose a Motion");
			}
		}

		ImGui::PopID();
	}

	ImGui::BeginDisabled(alias);
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint("##NewMotion", "Motion name", m_NewStateName.data(), m_NewStateName.size());
	ImGui::BeginDisabled(!m_NewStateName[0]);

	if (ImGui::Button("Create Motion"))
	{
		Create_State();
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();

	if (alias)
	{
		ImGui::TextWrapped("This placed Object retains its existing Motion and bindings.");
	}
}

// 호출 위치 · CWorldObjectTool::Load_Source
// resource && !resource->motionInstanceIds.empty() 조건을 만족하는 경우 resource를 반환한다. 그 밖에는 nullptr를 반환한다.
const WORLD_SEQUENCE_OBJECT_RESOURCE* CWorldObjectTool::Preview_Group() const
{
	const auto* resource = m_Document.Find_ObjectResource(m_SelectedGroup);

	return resource && !resource->motionInstanceIds.empty() ? resource : nullptr;
}

// 오브젝트 그룹의 이름·맵 앵커와 소속 모션을 편집하는 패널을 그리고 현재 편집할 모션을 선택하게 한다.
void CWorldObjectTool::Render_GroupDetail(WORLD_SEQUENCE_OBJECT_RESOURCE& resource)
{
	ImGui::SeparatorText(resource.displayName.c_str());

	if (EditText("Combined Motion Name", resource.displayName))
	{
		Mark_Dirty();
	}

	if (Render_MapAnchor(resource))
	{
		return;
	}

	const auto* current = m_Document.Find_Instance(m_SelectedInstance);
	const auto* sequence = current ? m_Document.Find_Template(current->templateId) : nullptr;

	// 판단 1. ‘Editing Motion’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Editing Motion", sequence ? sequence->displayName.c_str() : "Choose a row"))
	{
		for (const auto& id : resource.motionInstanceIds)
		{
			const auto* member = m_Document.Find_Instance(id);
			const auto* motion = member ? m_Document.Find_Template(member->templateId) : nullptr;
			ImGui::PushID(id.c_str());

			if (ImGui::Selectable(motion ? motion->displayName.c_str() : id.c_str(), id == m_SelectedInstance))
			{
				Select_State(id);
			}

			ImGui::PopID();
		}

		ImGui::EndCombo();
	}

	ImGui::TextDisabled("%zu motions in preview", resource.motionInstanceIds.size());
}

// 호출 위치 · CWorldObjectTool::Render_SelectedSequence
// 화면의 “Play at Player” 항목의 입력 분기에서 Play_AtPlayer를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_GroupSequence(const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const bool parentOverview)
{
	ImGui::SeparatorText(resource.displayName.c_str());

	const auto parentMotionIds = parentOverview ? StateIds(resource) : vector<string>{};
	const auto& motionIds = parentOverview ? parentMotionIds : resource.motionInstanceIds;

	if (parentOverview)
	{
		ImGui::TextDisabled("%zu motions", motionIds.size());

		if (motionIds.empty())
		{
			ImGui::TextDisabled("Create a Motion in Box Detail to add animation, transform and effects.");
			return;
		}
	}
	else
	{
		if (Render_SaveButton())
		{
			return;
		}

		ImGui::SameLine();

		if (ImGui::Button(m_Playing || (m_PreviewPreparationPending && m_PlayAfterPreparation) ? "Pause" : "Play"))
		{
			if (m_Playing || (m_PreviewPreparationPending && m_PlayAfterPreparation))
			{
				m_Playing = false;
				m_PlayAfterPreparation = false;
			}
			else
			{
				Play_Preview();
			}
		}

		ImGui::SameLine();
		Render_HistoryControls("ObjectGroupHistory");
		ImGui::SameLine();

		// 판단 1. ‘Play at Player’에 선택 입력이 들어온 프레임에만 Play_AtPlayer을 호출한다.
		if (ImGui::Button("Play at Player"))
		{
			Play_AtPlayer();
		}

		ImGui::SameLine();

		if (ImGui::Button("Stop / Restore"))
		{
			Stop_Preview();
			m_ClockMs = 0.f;
		}

		ImGui::SameLine();

		if (ImGui::Checkbox("Preview at Character", &m_PreviewAtCharacter))
		{
			m_PreviewDirty = m_PreviewActive;
		}
	}

	// Disabled rows remain on the authoring timeline, even when playback has a shorter span.
	float extent = 1.f;

	for (const auto& id : motionIds)
	{
		const auto* instance = m_Document.Find_Instance(id);
		const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

		if (sequence)
		{
			extent = (std::max)(extent,
								instance->startDelayMs +
									sequence->PresentationSpanMs() / (std::max)(.05f, instance->playbackSpeed));
		}
	}

	if (!parentOverview)
	{
		ImGui::TextDisabled(
			"%s | %.0f / %.0f ms (%s)",
			m_Dirty ? "Unsaved changes" : "Saved",
			m_ClockMs,
			extent,
			m_Playing ? "playing" : "paused");
	}

	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
	ImGui::SliderFloat("Zoom##ObjectTimeline", &m_Zoom, 1.f, 500.f, "%.1f px/s");

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Ctrl + mouse wheel: zoom at cursor");
	}

	ImGui::SameLine();

	if (ImGui::Button("Fit##ObjectTimeline"))
	{
		m_TimelineFitRequested = true;
	}

	if (!parentOverview)
	{
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
		float clock = m_ClockMs;

		if (ImGui::SliderFloat("Time ms##ObjectTimeline", &clock, 0.f, extent, "%.0f"))
		{
			Seek(clock);
		}
	}

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}

	if (!m_PreviewStatus.empty())
	{
		ImGui::TextWrapped("%s", m_PreviewStatus.c_str());
	}

	if (ImGui::CollapsingHeader("Details / Server Playback##ObjectTimeline"))
	{
		Render_SaveStatus();

		if (!parentOverview)
		{
			ImGui::TextWrapped(
				"Click a motion row or key to edit it in Object Detail. All %zu motions keep playing together.",
				resource.motionInstanceIds.size());
		}

		Render_ServerPlayControls();
	}

	const auto metrics = CompositionTimeline::GetCompactRowMetrics();
	vector<string> labels;

	// 판단 3. labels에 넣을 값은 motionIds의 각 항목에서 가져온다.
	for (const auto& id : motionIds)
	{
		const auto* instance = m_Document.Find_Instance(id);
		const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

		// 판단 3-1. sequence의 멤버 displayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!sequence)
		{
			continue;
		}

		labels.push_back(sequence->displayName);
		Append_ObjectTimelineLabels(*sequence, labels);
	}

	const float labelWidth = ObjectTimelineLabelWidth(labels);

	if (ImGui::BeginChild(
			"CombinedObjectTimeline",
			ImVec2(0.f, (std::max)(110.f, ImGui::GetContentRegionAvail().y)),
			true,
			ImGuiWindowFlags_HorizontalScrollbar))
	{
		const ImVec2 labelOrigin = ImGui::GetCursorScreenPos();
		const ImVec2 origin(labelOrigin.x + labelWidth, labelOrigin.y);
		auto* draw = ImGui::GetWindowDrawList();
		const uint32_t duration = static_cast<uint32_t>(std::ceil(extent));
		const float availableWidth = (std::max)(40.f, ImGui::GetContentRegionAvail().x - labelWidth - 24.f);

		if (m_TimelineFitRequested)
		{
			m_Zoom = CompositionTimeline::FitPixelsPerSecond(availableWidth, extent);
			m_TimelineFitRequested = false;
			ImGui::SetScrollX(0.f);
		}

		float width = (std::max)(availableWidth, extent * m_Zoom * .001f);
		float pixelsPerMs = m_Zoom * .001f;
		const auto& io = ImGui::GetIO();

		if (ImGui::IsWindowHovered() && io.KeyCtrl && io.MouseWheel != 0.f && !io.WantTextInput &&
			!ImGui::IsAnyItemActive())
		{
			const float oldScale = pixelsPerMs;

			m_Zoom = (std::clamp)(m_Zoom * std::pow(1.2f, io.MouseWheel), 1.f, 500.f);
			width = (std::max)(availableWidth, extent * m_Zoom * .001f);
			pixelsPerMs = m_Zoom * .001f;
			ImGui::SetScrollX(
				(std::max)(0.f, ImGui::GetScrollX() + (io.MousePos.x - origin.x) * (pixelsPerMs / oldScale - 1.f)));
		}

		ImGui::SetCursorScreenPos(origin);
		CompositionTimeline::DrawRuler(
			draw,
			origin,
			ImVec2(origin.x + width, origin.y + metrics.rulerHeight),
			duration,
			m_Zoom);
		ImGui::InvisibleButton("RulerSeek", ImVec2(width, metrics.rulerHeight));

		if (!parentOverview && ImGui::IsItemActive())
		{
			Seek((std::clamp)((ImGui::GetIO().MousePos.x - origin.x) / pixelsPerMs, 0.f, extent));
		}

		float y = origin.y + metrics.rulerHeight;

		for (const auto& id : motionIds)
		{
			auto* instance = m_Document.Find_Instance(id);
			auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

			// 판단 4. sequence의 멤버 displayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!sequence)
			{
				continue;
			}

			ImGui::PushID(id.c_str());

			const float speed = (std::max)(.05f, instance->playbackSpeed);
			const auto foldKey = "Motion|" + id;
			auto [fold, inserted] = m_TimelineLaneOpen.try_emplace(foldKey, true);
			CompositionTimeline::DrawCategoryLane(
				draw,
				ImVec2(labelOrigin.x, y),
				labelWidth + width,
				labelWidth,
				1u,
				metrics.laneHeight,
				nullptr,
				CompositionTimeline::StageLabelColor);

			if (Draw_ObjectTrackFold(
					"Motion",
					ImVec2(labelOrigin.x, y),
					labelWidth,
					metrics.laneHeight,
					sequence->displayName.c_str(),
					fold->second,
					CompositionTimeline::StageLabelColor,
					m_SelectedInstance == id))
			{
				Select_State(id);
				m_DetailOpen = true;
			}

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"%s / %.0f..%.0f ms. Arrow: fold. Name or box: select.",
					sequence->displayName.c_str(),
					float(instance->startDelayMs),
					instance->startDelayMs + sequence->PresentationSpanMs() / speed);
			}

			const float left = origin.x + instance->startDelayMs * pixelsPerMs;
			const float motionWidth =
				(std::max)(CompositionTimeline::MinimumBoxWidth, sequence->PresentationSpanMs() * pixelsPerMs / speed);
			const float boxTop = y + (metrics.laneHeight - metrics.boxHeight) * .5f;
			ImGui::SetCursorScreenPos(ImVec2(left, boxTop));
			ImGui::InvisibleButton("Select", ImVec2(motionWidth, metrics.boxHeight));

			// 판단 5. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Select_State을 호출한다.
			if (ImGui::IsItemClicked())
			{
				Select_State(id);
			}

			CompositionTimeline::DrawBox(
				draw,
				ImVec2(left, boxTop),
				ImVec2(left + motionWidth, boxTop + metrics.boxHeight),
				CompositionTimeline::StageColor,
				m_SelectedInstance == id,
				sequence->displayName.c_str(),
				false,
				false);
			y += metrics.laneHeight;

			if (fold->second)
			{
				y = Render_TimelineRows(
					*sequence,
					id,
					origin.x,
					y,
					width,
					labelWidth,
					pixelsPerMs,
					static_cast<float>(instance->startDelayMs),
					speed);
			}

			ImGui::PopID();
		}

		const float cursor = origin.x + (std::clamp)(m_ClockMs, 0.f, extent) * pixelsPerMs;
		draw->AddLine(ImVec2(cursor, origin.y), ImVec2(cursor, y), IM_COL32(255, 217, 68, 255), 2.f);
		ImGui::SetCursorScreenPos(labelOrigin);
		ImGui::Dummy(ImVec2(width + labelWidth, y - origin.y));
	}

	ImGui::EndChild();
}

// 선택한 미리보기 그룹, 인스턴스의 시퀀스 템플릿, 오브젝트 리소스 순으로 해당 편집 화면을 그린다.
void CWorldObjectTool::Render_SelectedSequence()
{
	// 판단 1. 선택 대상이 없으면 안내를 표시한다.
	auto* instance = m_Document.Find_Instance(m_SelectedInstance);
	auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	if (const auto* group = Preview_Group())
	{
		Render_GroupSequence(*group);
	}
	else if (sequence)
	{
		Render_Sequence(*sequence);
	}
	else if (const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject))
	{
		Render_GroupSequence(*resource, true);
	}
	else
	{
		ImGui::TextWrapped(
			"Select an Object to see all linked Motion, Animation and Effect rows, or a Motion to edit and play its timeline.");
	}
}

// 화면의 “Play at Player” 항목의 입력 분기에서 Play_AtPlayer를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_Sequence(WORLD_SEQUENCE_TEMPLATE& sequence)
{
	ImGui::SeparatorText(sequence.displayName.c_str());

	if (Render_SaveButton())
	{
		return;
	}

	ImGui::SameLine();

	if (ImGui::Button(m_Playing || (m_PreviewPreparationPending && m_PlayAfterPreparation) ? "Pause" : "Play"))
	{
		if (m_Playing || (m_PreviewPreparationPending && m_PlayAfterPreparation))
		{
			m_Playing = false;
			m_PlayAfterPreparation = false;
		}
		else
		{
			Play_Preview();
		}
	}

	ImGui::SameLine();
	Render_HistoryControls("ObjectMotionHistory");
	ImGui::SameLine();

	if (ImGui::Button("Play at Player"))
	{
		Play_AtPlayer();
	}

	ImGui::SameLine();

	if (ImGui::Button("Stop / Restore"))
	{
		Stop_Preview();
		m_ClockMs = 0.f;
	}

	const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
	const auto* selectedInstance = m_Document.Find_Instance(m_SelectedInstance);

	if (selectedInstance && selectedInstance->anchorKind == "WORLD")
	{
		ImGui::SameLine();

		// 판단 1. ‘Preview at Character’의 값이 실제로 바뀐 경우에만 m_PreviewDirty에 m_PreviewActive 값을 저장한다.
		if (ImGui::Checkbox("Preview at Character", &m_PreviewAtCharacter))
		{
			m_PreviewDirty = m_PreviewActive;

			if (m_PreviewActive)
			{
				Seek(m_ClockMs);
			}
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				m_CompositionPreviewPlacement
					? "Preview near the character. Clear to return to the selected World box transform."
					: "Preview at the current character without changing the saved Map position. Clear to preview the authored position.");
		}
	}

	ImGui::TextDisabled(
		"%s | %.0f / %.0f ms (%s)",
		m_Dirty ? "Unsaved changes" : "Saved",
		m_ClockMs,
		SpanMs(),
		m_Playing ? "playing" : "paused");
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
	ImGui::SliderFloat("Zoom##ObjectTimeline", &m_Zoom, 1.f, 500.f, "%.1f px/s");

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Ctrl + mouse wheel: zoom at cursor");
	}

	ImGui::SameLine();

	if (ImGui::Button("Fit##ObjectTimeline"))
	{
		m_TimelineFitRequested = true;
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
	float clock = (std::min)(m_ClockMs, SpanMs());

	if (ImGui::SliderFloat("Time ms##ObjectTimeline", &clock, 0.f, (std::max)(1.f, SpanMs()), "%.0f"))
	{
		Seek(clock);
	}

	ImGui::TextUnformatted("Selected Box");
	ImGui::SameLine();
	ImGui::BeginDisabled(
		(m_SelectedBoxKind != BOX_KIND::ANIMATION && m_SelectedBoxKind != BOX_KIND::EFFECT &&
		 m_SelectedBoxKind != BOX_KIND::COLLIDER) ||
		(m_SelectedBoxKind == BOX_KIND::ANIMATION && m_SelectedAnimationRow >= sequence.animationTracks.size()) ||
		(m_SelectedBoxKind == BOX_KIND::EFFECT && m_SelectedEffectRow >= sequence.effectTracks.size()) ||
		(m_SelectedBoxKind == BOX_KIND::COLLIDER && m_SelectedColliderRow >= sequence.colliderTracks.size()));

	if (ImGui::Button("Duplicate##SelectedBox"))
	{
		m_PendingCompositionEdit = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
	}

	ImGui::EndDisabled();

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}

	if (!m_PreviewStatus.empty())
	{
		ImGui::TextWrapped("%s", m_PreviewStatus.c_str());
	}

	if (ImGui::CollapsingHeader("Details / Server Playback##ObjectTimeline"))
	{
		Render_SaveStatus();

		if (selectedInstance)
		{
			ImGui::TextDisabled("On Complete: %s", MotionEndLabel(selectedInstance->motionEnd));
		}

		if (m_ClockMs >= SpanMs() && selectedInstance &&
			(selectedInstance->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP ||
			 selectedInstance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT))
		{
			ImGui::TextWrapped(
				"Completion motion active. This timeline still edits the selected Motion's first Lifetime; seek to 0 to restart it.");
		}

		ImGui::TextDisabled("Drag Stage right edge: change duration");
		Render_ServerPlayControls();
	}

	const auto metrics = CompositionTimeline::GetCompactRowMetrics();
	const float rowHeight = metrics.laneHeight;
	const bool showPhysics = resource && resource->sequenceInstanceId.empty() &&
							 (sequence.objectMotion.velocity.y != 0.f || sequence.objectMotion.acceleration.y != 0.f);
	vector<string> labels{"Stage"};

	if (showPhysics)
	{
		labels.push_back("Physics / Y offset");
	}

	Append_ObjectTimelineLabels(sequence, labels);

	const float labelWidth = ObjectTimelineLabelWidth(labels);
	const uint32_t timelineDuration = sequence.PresentationSpanMs();
	const float availableWidth = (std::max)(40.f, ImGui::GetContentRegionAvail().x - labelWidth - 24.f);
	float width = (std::max)(availableWidth, timelineDuration * m_Zoom * .001f);
	float pixelsPerMs = m_Zoom * .001f;

	if (ImGui::BeginChild(
			"ObjectTimeline",
			ImVec2(0, (std::max)(110.f, ImGui::GetContentRegionAvail().y)),
			true,
			ImGuiWindowFlags_HorizontalScrollbar))
	{
		const auto labelOrigin = ImGui::GetCursorScreenPos();
		const ImVec2 origin(labelOrigin.x + labelWidth, labelOrigin.y);

		if (m_TimelineFitRequested)
		{
			m_Zoom = CompositionTimeline::FitPixelsPerSecond(availableWidth, timelineDuration);
			width = (std::max)(availableWidth, timelineDuration * m_Zoom * .001f);
			pixelsPerMs = m_Zoom * .001f;
			m_TimelineFitRequested = false;
			ImGui::SetScrollX(0.f);
		}

		const auto& io = ImGui::GetIO();

		if (ImGui::IsWindowHovered() && io.KeyCtrl && io.MouseWheel != 0.f && !io.WantTextInput &&
			!ImGui::IsAnyItemActive())
		{
			const float oldScale = pixelsPerMs;

			m_Zoom = (std::clamp)(m_Zoom * std::pow(1.2f, io.MouseWheel), 1.f, 500.f);
			width = (std::max)(availableWidth, timelineDuration * m_Zoom * .001f);
			pixelsPerMs = m_Zoom * .001f;
			ImGui::SetScrollX(
				(std::max)(0.f, ImGui::GetScrollX() + (io.MousePos.x - origin.x) * (pixelsPerMs / oldScale - 1.f)));
		}

		auto* draw = ImGui::GetWindowDrawList();
		ImGui::SetCursorScreenPos(origin);
		CompositionTimeline::DrawRuler(
			draw,
			origin,
			ImVec2(origin.x + width, origin.y + metrics.rulerHeight),
			timelineDuration,
			m_Zoom);
		ImGui::InvisibleButton("RulerSeek", ImVec2(width, metrics.rulerHeight));

		if (ImGui::IsItemActive())
		{
			const auto* instance = m_Document.Find_Instance(m_SelectedInstance);
			const float local = (std::clamp)((ImGui::GetIO().MousePos.x - origin.x) / pixelsPerMs,
											 0.f,
											 static_cast<float>(timelineDuration));

			if (instance)
			{
				Seek(instance->startDelayMs + local / instance->playbackSpeed);
			}
		}

		const float stageY = origin.y + metrics.rulerHeight;
		const float stageBoxY = stageY + (rowHeight - metrics.boxHeight) * .5f;
		CompositionTimeline::DrawCategoryLane(
			draw,
			ImVec2(labelOrigin.x, stageY),
			labelWidth + width,
			labelWidth,
			1u,
			rowHeight,
			"Stage",
			CompositionTimeline::StageLabelColor);

		const float stageEndX =
			origin.x + (std::max)(CompositionTimeline::MinimumBoxWidth, sequence.durationMs * pixelsPerMs);

		ImGui::SetCursorScreenPos(ImVec2(origin.x, stageBoxY));
		ImGui::InvisibleButton("StageSelect", ImVec2((std::max)(1.f, stageEndX - origin.x - 7.f), metrics.boxHeight));

		// 판단 3. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 m_SelectedBoxKind에 BOX_KIND::STAGE 값을 저장한다.
		if (ImGui::IsItemClicked())
		{
			m_SelectedBoxKind = BOX_KIND::STAGE;
			m_DetailOpen = true;
		}

		CompositionTimeline::DrawBox(
			draw,
			ImVec2(origin.x, stageBoxY),
			ImVec2(stageEndX, stageBoxY + metrics.boxHeight),
			CompositionTimeline::StageColor,
			m_SelectedBoxKind == BOX_KIND::STAGE,
			sequence.displayName.c_str());
		WORLD_OBJECT_TRAVEL_DRAFT travel;
		string travelReason;
		const auto* stageResource = m_Document.Find_ObjectResource(m_SelectedObject);
		const bool travelOwned = stageResource && stageResource->sequenceInstanceId.empty() &&
								 ObjectTravel::Read(sequence, false, travel, travelReason);

		ImGui::BeginDisabled(travelOwned);
		ImGui::SetCursorScreenPos(ImVec2(stageEndX - 6.f, stageBoxY));
		ImGui::InvisibleButton("StageEndResize", ImVec2(12.f, metrics.boxHeight));

		if (ImGui::IsItemActivated())
		{
			m_SelectedBoxKind = BOX_KIND::STAGE;
			m_DetailOpen = true;
			m_StageResizeSequence = sequence.sequenceId;
			m_StageResizeOriginalMs = m_StageResizeDurationMs = sequence.durationMs;
			m_StageResizePixelsPerMs = pixelsPerMs;
		}

		if (ImGui::IsItemActive() && m_StageResizeSequence == sequence.sequenceId)
		{
			const double delta = ImGui::GetMouseDragDelta(0).x / m_StageResizePixelsPerMs;

			m_StageResizeDurationMs =
				static_cast<uint32_t>((std::clamp)(std::round(m_StageResizeOriginalMs + delta),
												   1.,
												   double(CWorldSequenceDocument::MAX_DURATION_MS)));

			const float x = origin.x + m_StageResizeDurationMs * pixelsPerMs;
			draw->AddLine(
				ImVec2(x, stageBoxY),
				ImVec2(x, stageBoxY + metrics.boxHeight),
				IM_COL32(255, 223, 87, 255),
				3.f);
			ImGui::SetTooltip("Stage: %u ms (release to apply)", m_StageResizeDurationMs);
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		}

		const bool applyStageResize = ImGui::IsItemDeactivated() && m_StageResizeSequence == sequence.sequenceId;
		ImGui::EndDisabled();

		if (applyStageResize)
		{
			const auto requested = m_StageResizeDurationMs;

			m_StageResizeSequence.clear();
			(void)Resize_Stage(sequence, requested);
		}

		const float rowsEnd = Render_TimelineRows(
			sequence,
			m_SelectedInstance,
			origin.x,
			stageY + rowHeight,
			width,
			labelWidth,
			pixelsPerMs);
		const float physicsHeight = rowHeight * 2.f;
		const float height = rowsEnd - origin.y + (showPhysics ? physicsHeight : 0.f);

		if (showPhysics)
		{
			const float top = rowsEnd;
			CompositionTimeline::DrawCategoryLane(
				draw,
				ImVec2(labelOrigin.x, top),
				labelWidth + width,
				labelWidth,
				1u,
				physicsHeight,
				"Physics / Y offset",
				CompositionTimeline::WorldLabelColor,
				true);
			draw->AddRectFilled(
				ImVec2(origin.x, top),
				ImVec2(origin.x + width, top + physicsHeight),
				IM_COL32(28, 49, 48, 255));

			const auto& motion = sequence.objectMotion;
			const float seconds = sequence.durationMs * .001f;
			const float physicsWidth = sequence.durationMs * pixelsPerMs;
			const auto sampleY = [&motion](float time)
			{
				return motion.velocity.y * time + .5f * motion.acceleration.y * time * time;
			};
			float minimum = (std::min)(0.f, sampleY(seconds));
			float maximum = (std::max)(0.f, sampleY(seconds));

			if (motion.acceleration.y != 0.f)
			{
				const float apex = -motion.velocity.y / motion.acceleration.y;

				if (apex > 0.f && apex < seconds)
				{
					minimum = (std::min)(minimum, sampleY(apex));
					maximum = (std::max)(maximum, sampleY(apex));
				}
			}

			const float range = (std::max)(.01f, maximum - minimum);

			if (std::isfinite(motion.velocity.y) && std::isfinite(motion.acceleration.y) && std::isfinite(minimum) &&
				std::isfinite(maximum) && std::isfinite(range))
			{
				for (int segment = 0; segment < 64; ++segment)
				{
					const float from = static_cast<float>(segment) / 64.f, to = static_cast<float>(segment + 1) / 64.f;
					draw->AddLine(
						ImVec2(
							origin.x + physicsWidth * from,
							top + physicsHeight - 4.f -
								(physicsHeight - 8.f) * (sampleY(seconds * from) - minimum) / range),
						ImVec2(
							origin.x + physicsWidth * to,
							top + physicsHeight - 4.f -
								(physicsHeight - 8.f) * (sampleY(seconds * to) - minimum) / range),
						IM_COL32(91, 217, 171, 255),
						2.f);
				}
			}

			ImGui::SetCursorScreenPos(ImVec2(origin.x, top));
			ImGui::InvisibleButton("PhysicsSeek", ImVec2(width, physicsHeight));

			if (ImGui::IsItemActive() && selectedInstance)
			{
				const float local = (std::clamp)((ImGui::GetIO().MousePos.x - origin.x) / pixelsPerMs,
												 0.f,
												 static_cast<float>(timelineDuration));

				Seek(selectedInstance->startDelayMs + local / selectedInstance->playbackSpeed);
			}

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"Drag to seek. Y offset range: %.3f to %.3f m. Added to Transform keys before spread, revolution and anchor rotation.",
					minimum,
					maximum);
			}
		}

		const auto* instance = m_Document.Find_Instance(m_SelectedInstance);
		const float local = instance ? (m_ClockMs - instance->startDelayMs) * instance->playbackSpeed : 0.f;
		const float cursorX = origin.x + (std::clamp)(local, 0.f, static_cast<float>(timelineDuration)) * pixelsPerMs;
		draw->AddLine(ImVec2(cursorX, origin.y), ImVec2(cursorX, origin.y + height), IM_COL32(255, 217, 68, 255), 2.f);
		ImGui::SetCursorScreenPos(labelOrigin);
		ImGui::Dummy(ImVec2(width + labelWidth, height));
	}

	ImGui::EndChild();
}

// 호출 위치 · CWorldObjectTool::Render_GroupSequence
float CWorldObjectTool::Render_TimelineRows(
	WORLD_SEQUENCE_TEMPLATE& sequence,
	const string& instanceId,
	const float originX,
	float y,
	const float width,
	const float labelWidth,
	const float pixelsPerMs,
	const float timeOffsetMs,
	const float playbackRate)
{
	// LANE가 boxes의 원소로 보관한다. 한 원소에는 kind, index 값이 함께 들어간다.
	struct BOX
	{
		BOX_KIND kind = BOX_KIND::TRANSFORM;
		size_t index = 0;
		string id, slot, label, reason;
		uint32_t start = 0, end = 0, windowEnd = 0, sourceIn = 0, sourceOut = 0, nativeEnd = 0;
		float sourceRate = 1.f;
		bool move = false, left = false, right = false, hold = false;
	};
	// CCharacterActionWorkbench::TIMELINE_DISPLAY_CACHE가 laneFirstRow의 원소로 보관한다. 한 원소에는 kind, slot 값이 함께 들어간다.
	struct LANE
	{
		BOX_KIND kind;
		string slot;
		vector<BOX> boxes;
	};
	vector<LANE> lanes;
	const auto add = [&](BOX box)
	{
		auto found = std::find_if(
			lanes.begin(),
			lanes.end(),
			[&](const auto& lane)
			{
				return lane.kind == box.kind && lane.slot == box.slot;
			});

		// 판단 1. lanes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 lanes에 결과를 추가한다.
		if (found == lanes.end())
		{
			lanes.push_back({box.kind, box.slot, {}});
			found = lanes.end() - 1;
		}

		found->boxes.push_back(std::move(box));
	};

	for (size_t index = 0; index < sequence.tracks.size(); ++index)
	{
		const auto& row = sequence.tracks[index];

		if (!Has_ObjectTransformKeys(row))
		{
			continue;
		}

		BOX box;
		box.index = index;
		box.id = box.slot = box.label = row.slotId;
		box.end = sequence.durationMs;
		box.reason = "Transform duration follows Stage. Drag an interior diamond to change a key time.";
		add(std::move(box));
	}

	for (size_t index = 0; index < sequence.animationTracks.size(); ++index)
	{
		const auto& row = sequence.animationTracks[index];
		BOX box;
		box.kind = BOX_KIND::ANIMATION;
		box.index = index;
		box.slot = row.slotId;
		box.id = row.slotId + "|" + row.clipName + "|" + std::to_string(row.startMs);
		box.label = row.displayName.empty() ? row.clipName : row.displayName;
		box.start = row.startMs;
		box.end = box.windowEnd = sequence.durationMs;

		for (const auto& next : sequence.animationTracks)
		{
			if (next.slotId == row.slotId && next.startMs > row.startMs)
			{
				box.end = box.windowEnd = (std::min)(box.end, next.startMs);
			}
		}

		const double nativeMs = Timeline_AnimationDuration(instanceId, row.slotId, row.clipName);
		box.nativeEnd = std::isfinite(nativeMs) && nativeMs > 0. ? static_cast<uint32_t>(std::ceil(nativeMs)) : 0u;
		box.sourceIn = row.sourceStartMs;
		box.sourceOut = row.sourceEndMs ? row.sourceEndMs : box.nativeEnd;
		box.sourceRate = row.playbackRate;
		box.hold = row.holdLastFrame;

		const bool finite = !row.loop && box.nativeEnd && box.sourceOut > box.sourceIn &&
							std::isfinite(row.playbackRate) && row.playbackRate > 0.f;

		if (finite)
		{
			// The next clip/Stage may cut the native source before its natural end.
			box.sourceOut = (std::min)(box.sourceOut,
									   static_cast<uint32_t>(std::floor(
										   box.sourceIn + double(box.windowEnd - box.start) * row.playbackRate)));

			if (box.sourceOut > box.sourceIn)
			{
				box.end = (std::min)(box.end,
									 static_cast<uint32_t>(std::ceil(
										 row.startMs + double(box.sourceOut - box.sourceIn) / row.playbackRate)));
			}

			box.move = box.left = box.sourceOut > box.sourceIn;
			box.right = box.sourceOut > box.sourceIn;

			if (!box.right)
			{
				box.reason = "This window is shorter than one source millisecond; use Box Detail.";
			}
		}
		else
		{
			box.reason = row.loop ? "Range Loop owns this window. Turn it off in Box Detail before moving or trimming."
								  : "Native clip range is unavailable; use Box Detail.";
		}

		add(std::move(box));
	}

	for (size_t index = 0; index < sequence.effectTracks.size(); ++index)
	{
		const auto& row = sequence.effectTracks[index];
		BOX box;
		box.kind = BOX_KIND::EFFECT;
		box.index = index;
		box.id = row.effectTrackId;
		box.slot = row.slotId;
		box.label = row.resourceId;
		box.start = sequence.EffectStartMs(row);
		box.end = box.start + row.durationMs;
		box.move = box.left = row.timing != "MOTION_END";
		box.right = true;

		if (!box.move)
		{
			box.reason = "Start follows Motion End. Drag the right edge for duration, or change timing in Box Detail.";
		}

		add(std::move(box));
	}

	for (size_t index = 0; index < sequence.colliderTracks.size(); ++index)
	{
		const auto& row = sequence.colliderTracks[index];
		BOX box;
		box.kind = BOX_KIND::COLLIDER;
		box.index = index;
		box.id = row.colliderTrackId;
		box.slot = row.slotId;
		box.label = row.behavior;
		box.start = row.startMs;
		box.end = box.start + row.durationMs;
		box.move = box.left = box.right = true;
		add(std::move(box));
	}

	const auto metrics = CompositionTimeline::GetCompactRowMetrics();
	auto* draw = ImGui::GetWindowDrawList();
	const auto timeX = [&](const double local)
	{
		return originX + float(timeOffsetMs + local / playbackRate) * pixelsPerMs;
	};
	const char* names[] = {"Transform", "Animation", "Effect", "Collider"};
	const ImU32 colors[] = {
		CompositionTimeline::WorldColor,
		CompositionTimeline::AnimationColor,
		CompositionTimeline::PresentationColor,
		CompositionTimeline::PresentationColor};
	const ImU32 labelColors[] = {
		CompositionTimeline::WorldLabelColor,
		CompositionTimeline::AnimationLabelColor,
		CompositionTimeline::PresentationLabelColor,
		CompositionTimeline::PresentationLabelColor};

	// 판단 2. intervals에 넣을 값은 lanes의 각 항목에서 가져온다.
	for (const auto& lane : lanes)
	{
		const auto laneIndex = static_cast<size_t>(lane.kind);
		const auto key = instanceId + "|" + std::to_string(laneIndex) + "|" + lane.slot;
		auto [state, inserted] = m_TimelineLaneOpen.try_emplace(key, true);
		ImGui::PushID(key.c_str());

		const string label = string(names[laneIndex]) + " / " + lane.slot;
		vector<CompositionTimeline::DISPLAY_INTERVAL> intervals;

		// 판단 2-1. intervals에 넣을 값은 lane.boxes의 각 항목에서 가져온다.
		for (const auto& box : lane.boxes)
		{
			intervals.push_back(
				{box.id,
				 timeOffsetMs + box.start / double(playbackRate),
				 (box.end - box.start) / double(playbackRate),
				 box.hold && box.windowEnd > box.end ? (box.windowEnd - box.end) / double(playbackRate) : 0.});
		}

		const auto layout = CompositionTimeline::AllocateDisplayRows(
			std::move(intervals),
			CompositionTimeline::MinimumBoxWidth / pixelsPerMs);

		// 배경·표시 행·hit rect는 같은 font 기준 행 높이를 사용한다. 접기는 저장 시각을 변경하지 않는다.
		CompositionTimeline::DrawCategoryLane(
			draw,
			ImVec2(originX - labelWidth, y),
			width + labelWidth,
			labelWidth,
			state->second ? layout.rowCount : 1u,
			metrics.laneHeight,
			nullptr,
			labelColors[laneIndex],
			laneIndex % 2 != 0);

		const bool selectedLane =
			instanceId == m_SelectedInstance && m_SelectedBoxKind == lane.kind &&
			std::any_of(
				lane.boxes.begin(),
				lane.boxes.end(),
				[&](const auto& box)
				{
					return box.index == (lane.kind == BOX_KIND::TRANSFORM   ? m_SelectedTrack
										 : lane.kind == BOX_KIND::ANIMATION ? m_SelectedAnimationRow
										 : lane.kind == BOX_KIND::EFFECT    ? m_SelectedEffectRow
																			: m_SelectedColliderRow);
				});

		if (Draw_ObjectTrackFold(
				"Lane",
				ImVec2(originX - labelWidth, y),
				labelWidth,
				metrics.laneHeight,
				label.c_str(),
				state->second,
				labelColors[laneIndex],
				selectedLane))
		{
			if (m_SelectedInstance != instanceId)
			{
				Select_State(instanceId);
			}

			m_SelectedBoxKind = lane.kind;
			m_DetailOpen = true;

			if (!selectedLane)
			{
				const auto index = lane.boxes.front().index;

				if (lane.kind == BOX_KIND::TRANSFORM)
				{
					m_SelectedTrack = index;
					m_SelectedKey = 0u;
				}
				else if (lane.kind == BOX_KIND::ANIMATION)
				{
					m_SelectedAnimationRow = index;
				}
				else if (lane.kind == BOX_KIND::EFFECT)
				{
					m_SelectedEffectRow = index;
				}
				else
				{
					m_SelectedColliderRow = index;
				}
			}
		}

		// 판단 2-2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"%s / %s (%zu boxes). Arrow: fold. Name: select.",
				names[laneIndex],
				lane.slot.c_str(),
				lane.boxes.size());
		}

		if (!state->second)
		{
			y += metrics.laneHeight;
			ImGui::PopID();
			continue;
		}

		for (const auto& box : lane.boxes)
		{
			const float top = y + metrics.laneHeight * static_cast<float>(layout.occurrenceRows.at(box.id)) +
							  (metrics.laneHeight - metrics.boxHeight) * .5f;
			const float left = timeX(box.start), semanticRight = timeX(box.end);
			const float right = (std::max)(left + CompositionTimeline::MinimumBoxWidth, semanticRight);
			const bool selected = instanceId == m_SelectedInstance && m_SelectedBoxKind == box.kind &&
								  (box.kind == BOX_KIND::TRANSFORM   ? m_SelectedTrack
								   : box.kind == BOX_KIND::ANIMATION ? m_SelectedAnimationRow
								   : box.kind == BOX_KIND::EFFECT    ? m_SelectedEffectRow
																	 : m_SelectedColliderRow) == box.index;

			if (box.hold && box.windowEnd > box.end)
			{
				draw->AddRectFilled(
					ImVec2(semanticRight, top),
					ImVec2(timeX(box.windowEnd), top + metrics.boxHeight),
					IM_COL32(70, 58, 83, 160));
				draw->AddText(
					ImVec2(semanticRight + 4.f, top + (metrics.boxHeight - ImGui::GetTextLineHeight()) * .5f),
					IM_COL32(160, 155, 170, 255),
					"Hold");
			}

			CompositionTimeline::DrawBox(
				draw,
				ImVec2(left, top),
				ImVec2(right, top + metrics.boxHeight),
				colors[laneIndex],
				selected,
				box.label.c_str(),
				box.left,
				box.right);
			ImGui::PushID(box.id.c_str());

			// Transform keys have their own hit items; do not let the bar capture them.
			if (box.kind != BOX_KIND::TRANSFORM)
			{
				ImGui::SetCursorScreenPos(ImVec2(left, top));
				ImGui::InvisibleButton("Box", ImVec2(right - left, metrics.boxHeight));

				if (ImGui::IsItemActivated())
				{
					if (m_SelectedInstance != instanceId)
					{
						Select_State(instanceId);
					}

					m_SelectedBoxKind = box.kind;
					m_DetailOpen = true;

					if (box.kind == BOX_KIND::ANIMATION)
					{
						m_SelectedAnimationRow = box.index;
					}
					else if (box.kind == BOX_KIND::EFFECT)
					{
						m_SelectedEffectRow = box.index;
					}
					else
					{
						m_SelectedColliderRow = box.index;
					}

					const auto gesture = CompositionTimeline::HitBoxGesture(
						ImGui::GetIO().MousePos.x,
						left,
						right,
						6.f,
						box.left,
						box.right);

					if (gesture != CompositionTimeline::BoxGesture::MOVE || box.move)
					{
						TIMELINE_DRAG edit;
						edit.instanceId = instanceId;
						edit.sequenceId = sequence.sequenceId;
						edit.boxId = box.id;
						edit.slotId = box.slot;
						edit.kind = box.kind;
						edit.gesture = static_cast<int>(gesture);

						if (box.kind == BOX_KIND::ANIMATION)
						{
							edit.clipName = sequence.animationTracks[box.index].clipName;
						}

						edit.revision = m_Document.Get_Revision();
						edit.originalStart = edit.start = box.start;
						edit.originalEnd = edit.end = box.end;
						edit.sourceIn = box.sourceIn;
						edit.sourceOut = box.sourceOut;
						edit.nativeEnd = box.nativeEnd;
						edit.sourceRate = box.sourceRate;
						edit.pixelsPerLocalMs = pixelsPerMs / playbackRate;
						m_TimelineDrag = std::move(edit);
					}
				}

				const bool dragging = m_TimelineDrag && m_TimelineDrag->instanceId == instanceId &&
									  m_TimelineDrag->boxId == box.id && m_TimelineDrag->kind == box.kind;

				if (dragging && ImGui::IsItemActive() && ImGui::IsMouseDragging(0))
				{
					auto& edit = *m_TimelineDrag;
					auto delta =
						static_cast<int64_t>(std::llround(ImGui::GetMouseDragDelta(0).x / edit.pixelsPerLocalMs));
					const auto gesture = static_cast<CompositionTimeline::BoxGesture>(edit.gesture);
					const int64_t maximum = CWorldSequenceDocument::MAX_DURATION_MS;

					if (gesture == CompositionTimeline::BoxGesture::MOVE)
					{
						delta = (std::clamp)(delta, -int64_t(edit.originalStart), maximum - edit.originalEnd);
					}
					else if (gesture == CompositionTimeline::BoxGesture::TRIM_START)
					{
						delta = (std::clamp)(delta,
											 -int64_t(edit.originalStart),
											 int64_t(edit.originalEnd) - edit.originalStart - 1);
					}
					else
					{
						delta = (std::clamp)(delta,
											 int64_t(edit.originalStart) - edit.originalEnd + 1,
											 maximum - edit.originalEnd);
					}

					edit.start = static_cast<uint32_t>(
						int64_t(edit.originalStart) +
						(gesture != CompositionTimeline::BoxGesture::TRIM_END ? delta : 0));
					edit.end = static_cast<uint32_t>(
						int64_t(edit.originalEnd) +
						(gesture != CompositionTimeline::BoxGesture::TRIM_START ? delta : 0));

					if (box.kind == BOX_KIND::ANIMATION)
					{
						const auto sourceDelta = static_cast<int64_t>(std::llround(delta * edit.sourceRate));
						edit.sourceIn = static_cast<uint32_t>(
							(std::clamp)(int64_t(box.sourceIn) +
											 (gesture == CompositionTimeline::BoxGesture::TRIM_START ? sourceDelta : 0),
										 int64_t{0},
										 int64_t(box.sourceOut) - 1));
						edit.sourceOut = static_cast<uint32_t>(
							(std::clamp)(int64_t(box.sourceOut) +
											 (gesture == CompositionTimeline::BoxGesture::TRIM_END ? sourceDelta : 0),
										 int64_t(edit.sourceIn) + 1,
										 int64_t(box.nativeEnd)));

						if (gesture == CompositionTimeline::BoxGesture::TRIM_START)
						{
							edit.start = static_cast<uint32_t>(
								(std::max)(0.,
										   std::round(
											   edit.originalStart +
											   (double(edit.sourceIn) - box.sourceIn) / edit.sourceRate)));
						}

						edit.end = static_cast<uint32_t>(
							std::ceil(edit.start + double(edit.sourceOut - edit.sourceIn) / edit.sourceRate));
					}

					edit.changed = edit.start != edit.originalStart || edit.end != edit.originalEnd ||
								   edit.sourceIn != box.sourceIn || edit.sourceOut != box.sourceOut;
					draw->AddRect(
						ImVec2(timeX(edit.start), top),
						ImVec2(timeX(edit.end), top + metrics.boxHeight),
						IM_COL32(255, 224, 92, 255),
						3.f,
						0,
						2.f);

					if (ImGui::IsMouseDragging(0))
					{
						ImGui::SetTooltip("%u..%u ms (Motion local time; release to apply)", edit.start, edit.end);
					}
				}

				if (dragging && ImGui::IsItemDeactivated())
				{
					m_TimelineDrag->pending = true;
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"%s / %u..%u ms (Motion local)\n%s",
						box.label.c_str(),
						box.start,
						box.end,
						box.reason.empty() ? "Drag body to move; drag edges to trim. Save commits the draft."
										   : box.reason.c_str());
				}
			}
			else
			{
				auto& track = sequence.tracks[box.index];

				if (ImGui::IsWindowHovered() &&
					ImGui::IsMouseHoveringRect(ImVec2(left, top), ImVec2(right, top + metrics.boxHeight)) &&
					ImGui::IsMouseClicked(0))
				{
					if (m_SelectedInstance != instanceId)
					{
						Select_State(instanceId);
					}

					m_SelectedBoxKind = BOX_KIND::TRANSFORM;
					m_SelectedTrack = box.index;
					m_SelectedKey = 0;
				}

				for (size_t keyIndex = 0; keyIndex < track.keys.size(); ++keyIndex)
				{
					auto& key = track.keys[keyIndex];
					const float x = timeX(key.timeMs), centre = top + metrics.boxHeight * .5f;
					draw->AddQuadFilled(
						ImVec2(x, centre - 6),
						ImVec2(x + 6, centre),
						ImVec2(x, centre + 6),
						ImVec2(x - 6, centre),
						selected && m_SelectedKey == keyIndex ? IM_COL32(255, 223, 87, 255) : IM_COL32_WHITE);
					ImGui::PushID(static_cast<int>(keyIndex));
					ImGui::SetCursorScreenPos(ImVec2(x - 7.f, top + 2.f));
					ImGui::InvisibleButton("Key", ImVec2(14.f, metrics.boxHeight - 4.f));

					// 판단 2-3. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 m_SelectedTrack에 box.index 값을 저장한다.
					if (ImGui::IsItemClicked())
					{
						if (m_SelectedInstance != instanceId)
						{
							Select_State(instanceId);
						}

						m_SelectedTrack = box.index;
						m_SelectedKey = keyIndex;
						m_SelectedBoxKind = BOX_KIND::TRANSFORM;
					}

					// 판단 2-4. 1를 track.keys의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
					if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0) && keyIndex > 0 &&
						keyIndex + 1 < track.keys.size())
					{
						const float local =
							((ImGui::GetIO().MousePos.x - originX) / pixelsPerMs - timeOffsetMs) * playbackRate;
						const auto time =
							static_cast<uint32_t>((std::clamp)(local,
															   float(track.keys[keyIndex - 1].timeMs + 1),
															   float(track.keys[keyIndex + 1].timeMs - 1)));

						if (key.timeMs != time)
						{
							key.timeMs = time;
							Mark_Dirty();
						}
					}

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"%s / %u ms\nInterior keys can move; endpoints follow Stage.",
							track.slotId.c_str(),
							key.timeMs);
					}

					ImGui::PopID();
				}
			}

			ImGui::PopID();
		}

		y += metrics.laneHeight * static_cast<float>(layout.rowCount);
		ImGui::PopID();
	}

	return y;
}

// m_TimelineDrag에 보관한 참조를 해제한다. m_Document.Find_Template에 edit.sequenceId를 인자로 전달한다.
void CWorldObjectTool::Commit_TimelineDrag()
{
	if (!m_TimelineDrag || !m_TimelineDrag->pending)
	{
		return;
	}

	const auto edit = *m_TimelineDrag;

	m_TimelineDrag.reset();

	if (!edit.changed)
	{
		return;
	}

	if (m_PublishProcess || m_Document.Get_Revision() != edit.revision)
	{
		m_Status = "Timeline changed during the drag. Existing draft preserved; drag the current box again.";
		return;
	}

	// 판단 1. BOX_KIND::ANIMATION 상태에 들어온 경우의 동작은 Edit_AnimationTimeline 호출로 처리한다.
	if (edit.kind == BOX_KIND::ANIMATION)
	{
		(void)Edit_AnimationTimeline(
			edit.instanceId,
			edit.slotId,
			edit.clipName,
			edit.originalStart,
			edit.start,
			edit.sourceIn,
			edit.sourceOut,
			m_Status);
		return;
	}

	auto* sequence = m_Document.Find_Template(edit.sequenceId);
	const auto* instance = m_Document.Find_Instance(edit.instanceId);

	if (!sequence || !instance || instance->templateId != edit.sequenceId || edit.end <= edit.start)
	{
		return;
	}

	auto candidate = m_Document;
	auto* staged = candidate.Find_Template(edit.sequenceId);
	bool found = false;

	if (edit.kind == BOX_KIND::EFFECT)
	{
		for (auto& row : staged->effectTracks)
		{
			if (row.effectTrackId == edit.boxId)
			{
				if (staged->EffectStartMs(row) != edit.originalStart ||
					row.durationMs != edit.originalEnd - edit.originalStart)
				{
					break;
				}

				if (row.timing == "MOTION_END" && edit.start != edit.originalStart)
				{
					break;
				}

				if (row.timing != "MOTION_END")
				{
					row.startMs = edit.start;
				}

				row.durationMs = edit.end - edit.start;
				found = true;
				break;
			}
		}
	}

	if (edit.kind == BOX_KIND::COLLIDER)
	{
		for (auto& row : staged->colliderTracks)
		{
			if (row.colliderTrackId == edit.boxId)
			{
				if (row.startMs != edit.originalStart || row.durationMs != edit.originalEnd - edit.originalStart)
				{
					break;
				}

				row.startMs = edit.start;
				row.durationMs = edit.end - edit.start;
				found = true;
				break;
			}
		}
	}

	string validation;

	if (!found || !candidate.Validate(m_MapTargets, m_DeployTargets, validation))
	{
		m_Status = "Timeline edit refused: " + (found ? validation : "the selected box changed") +
				   ". Existing draft preserved.";
		return;
	}

	*sequence = std::move(*staged);
	m_EditedMotionIds.insert(edit.sequenceId);
	Mark_Dirty();
	m_Status = "Timeline timing updated. Save commits the World draft.";
}

// instance->bindings에서 slotId 값이 slotId와 일치하는 항목을 찾는다.
double CWorldObjectTool::Timeline_AnimationDuration(
	const string& instanceId, const string& slotId, const string& clipName)
{
	const auto* instance = m_Document.Find_Instance(instanceId);

	// 판단 1. instance의 멤버 bindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!instance)
	{
		return 0.;
	}

	const auto binding = std::find_if(
		instance->bindings.begin(),
		instance->bindings.end(),
		[&](const auto& row)
		{
			return row.slotId == slotId;
		});
	const auto* resource =
		binding != instance->bindings.end() && binding->targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE
			? m_Document.Find_ObjectResource(binding->targetId)
			: nullptr;

	// 판단 2. resource의 멤버 modelAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!resource || !resource->sequenceInstanceId.empty() || resource->modelAssetId.empty())
	{
		return 0.;
	}

	const auto [cached, inserted] = m_TimelineAnimationCatalogs.try_emplace(resource->modelAssetId);

	if (inserted)
	{
		vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> catalog;
		string status;
		const auto path = CRuntimeAssetRoot::Resolve(resource->modelAssetId);

		if (!path.empty() && Engine::CWModelDecoder::Read_AnimationCatalog(path, catalog, status))
		{
			// 판단 3. cached->second에 넣을 값은 catalog의 각 항목에서 가져온다.
			for (const auto& row : catalog)
			{
				cached->second.push_back(
					{row.name, double(row.durationTicks) / Engine::CAnimation::COOKED_TICK_RATE * 1000.});
			}
		}
	}

	for (const auto& row : cached->second)
	{
		if (row.clipName == clipName)
		{
			return row.durationMs;
		}
	}

	return 0.;
}

// 호출 위치 · CWorldObjectTool::Apply_AnimationEdit
// sequence.animationTracks가 비어 있는 경우 true를 반환한다. 0u 값을 인자 outEnd에 기록한다.
bool CWorldObjectTool::Animation_EndMs(
	const WORLD_SEQUENCE_TEMPLATE& sequence, const bool preserveWindows, uint32_t& outEnd)
{
	outEnd = 0u;

	// 판단 1. sequence.animationTracks에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (sequence.animationTracks.empty())
	{
		return true;
	}

	Refresh_AnimationResources();

	if (!m_AnimationCatalogReady)
	{
		m_Status = "Cannot resolve native Animation lengths: " + m_AnimationResourceStatus;
		return false;
	}

	double end = 0.;

	for (const auto& clip : sequence.animationTracks)
	{
		const auto source = std::find_if(
			m_AnimationResources.begin(),
			m_AnimationResources.end(),
			[&](const auto& row)
			{
				return row.clipName == clip.clipName;
			});

		// 판단 2. clip.playbackRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (source == m_AnimationResources.end() || !std::isfinite(clip.playbackRate) || clip.playbackRate <= 0.f ||
			clip.sourceStartMs > source->durationMs)
		{
			m_Status = "Cannot resize Stage: missing or invalid native Animation " + clip.clipName;
			return false;
		}

		const double sourceEnd =
			clip.sourceEndMs ? (std::min)(double(clip.sourceEndMs), source->durationMs) : source->durationMs;

		if (sourceEnd <= clip.sourceStartMs)
		{
			m_Status = "Cannot resize Stage: empty native Animation range " + clip.clipName;
			return false;
		}

		double nativeEnd =
			clip.startMs + (std::max)(1., std::ceil((sourceEnd - clip.sourceStartMs) / clip.playbackRate));

		// Earlier clips already end at the next authored clip, regardless of their natural duration.
		for (const auto& next : sequence.animationTracks)
		{
			if (next.slotId == clip.slotId && next.startMs > clip.startMs)
			{
				nativeEnd = (std::min)(nativeEnd, double(next.startMs));
			}
		}

		if (preserveWindows)
		{
			nativeEnd = (std::min)(nativeEnd, double(sequence.durationMs));
		}

		end = (std::max)(end, nativeEnd);
	}

	if (!std::isfinite(end) || end < 1. || end > CWorldSequenceDocument::MAX_DURATION_MS)
	{
		m_Status = "Native Animation range exceeds the Stage limit.";
		return false;
	}

	outEnd = static_cast<uint32_t>(end);

	return true;
}

// 호출 위치 · CWorldObjectTool::Render_Detail
// durationMs 값이 sequence.durationMs와 같은 경우 true를 반환한다.
bool CWorldObjectTool::Resize_Stage(WORLD_SEQUENCE_TEMPLATE& sequence, const uint32_t durationMs)
{
	if (durationMs == sequence.durationMs)
	{
		return true;
	}

	uint32_t required = 0u;

	// 판단 1. 구간을 줄이면 기존 애니메이션의 끝이 새 길이 밖으로 나갈 수 있다. 확대와 달리 축소 전에 남길 재생 범위를 검사한다.
	if (durationMs < sequence.durationMs && !Animation_EndMs(sequence, true, required))
	{
		return false;
	}

	if (!m_Document.Resize_TimelineDuration(
			sequence.sequenceId,
			durationMs,
			required,
			m_MapTargets,
			m_DeployTargets,
			m_Status))
	{
		return false;
	}

	Mark_Dirty();

	return true;
}

// 화면의 “Rotation Offset (deg)” 항목의 입력 분기에서 XMStoreFloat4를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_KeyEditor(WORLD_SEQUENCE_TEMPLATE& sequence)
{
	// 판단 1. ‘Transform’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (!sequence.tracks.empty() && ImGui::CollapsingHeader("Transform##ObjectKeys", ImGuiTreeNodeFlags_DefaultOpen))
	{
		m_SelectedTrack = (std::min)(m_SelectedTrack, sequence.tracks.size() - 1);

		// 판단 1-1. ‘Target Track’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Target Track", sequence.tracks[m_SelectedTrack].slotId.c_str()))
		{
			for (size_t index = 0; index < sequence.tracks.size(); ++index)
			{
				if (ImGui::Selectable(sequence.tracks[index].slotId.c_str(), index == m_SelectedTrack))
				{
					m_SelectedTrack = index;
					m_SelectedKey = 0;
					m_SelectedBoxKind = BOX_KIND::TRANSFORM;
				}
			}

			ImGui::EndCombo();
		}

		auto& track = sequence.tracks[m_SelectedTrack];

		if (!track.keys.empty())
		{
			m_SelectedKey = (std::min)(m_SelectedKey, track.keys.size() - 1);
			auto& key = track.keys[m_SelectedKey];

			if (ImGui::BeginCombo("Keyframe", (std::to_string(key.timeMs) + " ms").c_str()))
			{
				for (size_t index = 0; index < track.keys.size(); ++index)
				{
					if (ImGui::Selectable(
							(std::to_string(track.keys[index].timeMs) + " ms").c_str(),
							m_SelectedKey == index))
					{
						m_SelectedKey = index;
					}
				}

				ImGui::EndCombo();
			}

			auto& selected = track.keys[m_SelectedKey];
			const bool endpoint = m_SelectedKey == 0 || m_SelectedKey + 1 == track.keys.size();
			bool changed = false;
			ImGui::BeginDisabled(endpoint);

			if (!endpoint)
			{
				changed |= EditUInt(
					"Key Time (ms)",
					selected.timeMs,
					track.keys[m_SelectedKey + 1].timeMs - 1,
					track.keys[m_SelectedKey - 1].timeMs + 1);
			}
			else
			{
				ImGui::Text("Endpoint: %u ms", selected.timeMs);
			}

			ImGui::EndDisabled();
			changed |= ImGui::DragFloat3("Position Offset (m)", &selected.positionOffset.x, .01f);

			auto degrees = QuaternionEuler(selected.rotationQuaternion);

			if (ImGui::DragFloat3("Rotation Offset (deg)", &degrees.x, .25f))
			{
				XMStoreFloat4(
					&selected.rotationQuaternion,
					XMQuaternionRotationRollPitchYaw(
						XMConvertToRadians(degrees.x),
						XMConvertToRadians(degrees.y),
						XMConvertToRadians(degrees.z)));
				changed = true;
			}

			changed |= ImGui::DragFloat3(
				"Scale Multiplier",
				&selected.scaleMultiplier.x,
				.01f,
				.001f,
				1000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::Checkbox("Visible", &selected.visible);

			if (changed)
			{
				Mark_Dirty();
			}

			ImGui::BeginDisabled(endpoint);

			if (ImGui::Button("Delete Key"))
			{
				track.keys.erase(track.keys.begin() + m_SelectedKey);
				m_SelectedKey = 0;
				Mark_Dirty();
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(track.keys.size() >= CWorldSequenceDocument::MAX_KEY_COUNT || sequence.durationMs < 2);

			if (ImGui::Button("Add Key at Cursor"))
			{
				const auto* instance = m_Document.Find_Instance(m_SelectedInstance);
				const float local = instance ? (m_ClockMs - instance->startDelayMs) * instance->playbackSpeed : 0.f;
				const uint32_t time =
					static_cast<uint32_t>((std::clamp)(local, 1.f, static_cast<float>(sequence.durationMs - 1)));
				auto at = std::lower_bound(
					track.keys.begin(),
					track.keys.end(),
					time,
					[](const auto& value, uint32_t clock)
					{
						return value.timeMs < clock;
					});

				m_SelectedKey = at - track.keys.begin();

				if (at == track.keys.end() || at->timeMs != time)
				{
					auto added = CWorldSequencePlayer::Sample_Track(sequence, track, static_cast<float>(time));
					added.timeMs = time;
					track.keys.insert(at, added);
					Mark_Dirty();
				}
			}

			ImGui::EndDisabled();
		}
	}

	if (m_FocusAnimationClips)
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	const bool showClips = ImGui::CollapsingHeader("Animation Clips", ImGuiTreeNodeFlags_DefaultOpen);

	if (m_FocusAnimationClips)
	{
		ImGui::SetScrollHereY(0.f);
		m_FocusAnimationClips = false;
	}

	if (showClips)
	{
		const auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);

		if (m_AnimationObjectId != m_SelectedObject || (resource && m_AnimationModelAssetId != resource->modelAssetId))
		{
			Refresh_AnimationResources();
		}

		ImGui::Text("%zu clips on this Motion", sequence.animationTracks.size());
		ImGui::TextWrapped(
			"Choose a native clip, trim its Source In/Out, and repeat that range inside its timeline window.");

		if (ImGui::SmallButton("Refresh Native Clips"))
		{
			Refresh_AnimationResources();
		}

		if (!m_AnimationCatalogReady)
		{
			ImGui::TextWrapped("%s", m_AnimationResourceStatus.c_str());
		}

		ImGui::InputTextWithHint(
			"##ClipEditSearch",
			"Search native clip",
			m_AnimationSearch.data(),
			m_AnimationSearch.size());

		const auto search = Lower(m_AnimationSearch.data());

		for (size_t index = 0; index < sequence.animationTracks.size(); ++index)
		{
			const auto original = sequence.animationTracks[index];
			auto edited = original;
			ImGui::PushID(static_cast<int>(index));
			uint32_t endMs = sequence.durationMs;

			for (const auto& next : sequence.animationTracks)
			{
				if (next.slotId == original.slotId && next.startMs > original.startMs)
				{
					endMs = (std::min)(endMs, next.startMs);
				}
			}

			ImGui::Separator();

			const auto label = std::to_string(index + 1u) + ". " +
							   (original.displayName.empty() ? original.clipName : original.displayName);

			if (ImGui::Selectable(
					label.c_str(),
					m_SelectedBoxKind == BOX_KIND::ANIMATION && m_SelectedAnimationRow == index))
			{
				m_SelectedAnimationRow = index;
				m_SelectedBoxKind = BOX_KIND::ANIMATION;
			}

			ImGui::Text("%u - %u ms (%u ms)", original.startMs, endMs, endMs - original.startMs);

			if (ImGui::SmallButton("Duplicate Clip"))
			{
				Duplicate_TimelineBox(sequence, true, index);
				ImGui::PopID();
				break;
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("Split at Cursor"))
			{
				Split_AnimationAtCursor(sequence, index);
				ImGui::PopID();
				break;
			}

			bool changed = EditText("Clip display name", edited.displayName);

			if (ImGui::BeginCombo("Native Clip", edited.clipName.c_str()))
			{
				for (const auto& native : m_AnimationResources)
				{
					if (!search.empty() && Lower(native.clipName).find(search) == string::npos)
					{
						continue;
					}

					if (ImGui::Selectable(native.clipName.c_str(), native.clipName == edited.clipName))
					{
						edited.clipName = native.clipName;
						edited.displayName = native.clipName;
						edited.sourceStartMs = 0u;
						edited.sourceEndMs = 0u;
						changed = true;
					}

					// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("Native duration: %.3f ms", native.durationMs);
					}
				}

				ImGui::EndCombo();
			}

			uint32_t minimum = 0u, maximum = sequence.durationMs - 1u;
			uint32_t maximumEnd =
				endMs == sequence.durationMs ? CWorldSequenceDocument::MAX_DURATION_MS : sequence.durationMs - 1u;
			bool first = true;

			for (size_t other = 0; other < sequence.animationTracks.size(); ++other)
			{
				const auto& next = sequence.animationTracks[other];

				// 판단 3. 이번 순회가 찾는 슬롯 ID는 original다. next.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (other == index || next.slotId != original.slotId)
				{
					continue;
				}

				if (next.startMs < original.startMs)
				{
					minimum = (std::max)(minimum, next.startMs + 1u);
					first = false;
				}

				if (next.startMs > original.startMs)
				{
					maximum = (std::min)(maximum, next.startMs - 1u);
				}

				if (next.startMs > endMs)
				{
					maximumEnd = (std::min)(maximumEnd, next.startMs - 1u);
				}
			}

			ImGui::BeginDisabled(first);
			changed |= EditUInt("Clip Start (ms)", edited.startMs, maximum, minimum);
			ImGui::EndDisabled();
			uint32_t editedEnd = endMs;
			changed |= EditUInt("Clip End (ms)", editedEnd, maximumEnd, edited.startMs + 1u);
			ImGui::TextDisabled("Clip End moves the next clip boundary; the last clip ends with this Motion.");

			const auto native = std::find_if(
				m_AnimationResources.begin(),
				m_AnimationResources.end(),
				[&](const auto& row)
				{
					return row.clipName == edited.clipName;
				});
			const uint32_t nativeEnd =
				native == m_AnimationResources.end()
					? CWorldSequenceDocument::MAX_DURATION_MS
					: static_cast<uint32_t>((std::clamp)(std::ceil(native->durationMs),
														 1.,
														 double(CWorldSequenceDocument::MAX_DURATION_MS)));
			const uint32_t sourceEnd = edited.sourceEndMs ? edited.sourceEndMs : nativeEnd;
			changed |= EditUInt("Source In (ms)", edited.sourceStartMs, sourceEnd - 1u);
			bool fullSource = edited.sourceEndMs == 0u;

			if (ImGui::Checkbox("Use native end", &fullSource))
			{
				edited.sourceEndMs = fullSource ? 0u : nativeEnd;
				changed = true;
			}

			ImGui::BeginDisabled(fullSource);
			uint32_t sourceOut = edited.sourceEndMs ? edited.sourceEndMs : nativeEnd;

			if (EditUInt("Source Out (ms)", sourceOut, nativeEnd, edited.sourceStartMs + 1u))
			{
				edited.sourceEndMs = sourceOut;
				changed = true;
			}

			ImGui::EndDisabled();
			changed |= ImGui::DragFloat(
				"Clip Speed",
				&edited.playbackRate,
				.01f,
				.05f,
				8.f,
				"%.2f",
				ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::Checkbox("Range Loop", &edited.loop);
			changed |= ImGui::Checkbox("Hold Range End", &edited.holdLastFrame);

			const double rangeMs = double(edited.sourceEndMs ? edited.sourceEndMs : nativeEnd) - edited.sourceStartMs;
			const double cycleMs = rangeMs / edited.playbackRate;

			if (cycleMs > 0.)
			{
				ImGui::TextDisabled(
					"One range: %.1f ms; window: %.2f cycles",
					cycleMs,
					(editedEnd - edited.startMs) / cycleMs);
			}

			if (changed)
			{
				Apply_AnimationEdit(sequence, index, edited, editedEnd);
				ImGui::PopID();
				break;
			}

			if (ImGui::SmallButton("Remove Clip"))
			{
				Remove_TimelineBox(sequence, BOX_KIND::ANIMATION, index);
				ImGui::PopID();
				break;
			}

			ImGui::PopID();
		}

		ImGui::TextWrapped(
			"Duplicate repeats this box and shifts later clips on this actor. Camera, sound and other actors keep their timing.");

		if (!resource || resource->sequenceInstanceId.empty())
		{
			ImGui::TextWrapped("Append more native clips from the Animation Resources tab.");
		}
	}
}

// 화면의 “Refresh Files” 항목의 입력 분기에서 m_PhysicalScan.Begin를 호출해 편집 명령을 적용한다.
void CWorldObjectTool::Render_PhysicalResources()
{
	ImGui::SeparatorText("Physical Resources");

	if (!m_SelectedInstance.empty())
	{
		ImGui::TextWrapped("Select the parent Object to change its shared model or texture.");
	}

	if (!m_PhysicalScanned)
	{
		m_PhysicalScanRunning = m_PhysicalScan.Begin({"Effect", "Map", "Deploy", "Character"}, m_PhysicalStatus);
		m_PhysicalScanned = true;
	}

	ImGui::BeginDisabled(m_PhysicalScanRunning);

	if (ImGui::Button("Refresh Files"))
	{
		m_PhysicalScanRunning = m_PhysicalScan.Begin({"Effect", "Map", "Deploy", "Character"}, m_PhysicalStatus);
	}

	ImGui::EndDisabled();

	if (m_PhysicalScanRunning)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("Scanning files...");
	}

	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::Combo("##AssignSlot", &m_PhysicalSlot, "Model (.wmodel)\0Diffuse (.dds)\0"))
	{
		Rebuild_PhysicalTree();
	}

	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::InputTextWithHint(
			"##PhysicalSearch",
			"Search full relative path",
			m_PhysicalSearch.data(),
			m_PhysicalSearch.size()))
	{
		Rebuild_PhysicalTree();
	}

	ImGui::TextDisabled("%zu matching files", m_PhysicalTree.iRecursiveLeafCount);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", m_PhysicalStatus.c_str());
	}

	if (ImGui::BeginChild(
			"PhysicalResourceFolders",
			ImVec2(0, (std::max)(100.f, ImGui::GetContentRegionAvail().y * .40f)),
			true))
	{
		RenderResourceTree(
			m_PhysicalTree,
			[this](size_t index)
			{
				// 판단 2. index를 m_PhysicalAssets의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (index >= m_PhysicalAssets.size())
				{
					return;
				}

				const auto& asset = m_PhysicalAssets[index];
				ImGui::PushID(asset.assetId.c_str());
				auto* resource = m_Document.Find_ObjectResource(m_SelectedObject);
				ImGui::BeginDisabled(!resource || !m_SelectedInstance.empty() || !resource->sequenceInstanceId.empty());

				if (ImGui::Selectable(
						asset.fileName.c_str(),
						asset.assetId == m_SelectedPhysical && (asset.kind != PHYSICAL_RESOURCE_KIND::MODEL ||
																m_AnimationCandidateObjectId == m_SelectedObject)))
				{
					m_SelectedPhysical = asset.assetId;
					m_NativeResourceSelected = true;
					m_SelectedBoxKind = BOX_KIND::NONE;

					if (asset.kind == PHYSICAL_RESOURCE_KIND::MODEL)
					{
						m_AnimationCandidateModelAssetId = asset.assetId;
						m_AnimationCandidateObjectId = m_SelectedObject;
						Refresh_AnimationResources();
						m_Status =
							"Model candidate selected. Assign Model updates the parent Object; its child motions keep their clip bindings.";
					}
					else
					{
						resource->diffuseTextureAssetId = asset.assetId;

						const auto pristinePattern = m_PristinePatternId;

						Mark_Dirty();
						m_PristinePatternId = pristinePattern;
						m_Status =
							"Assigned diffuse " + asset.assetId + ". Save stores it on " + resource->displayName + ".";
					}
				}

				ImGui::EndDisabled();

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", asset.assetId.c_str());
				}

				ImGui::PopID();
			});
	}

	ImGui::EndChild();
}

// 현재 검색 조건과 리소스 원본을 사용해 월드 오브젝트의 물리 폴더 탐색 트리를 다시 만든다.
void CWorldObjectTool::Rebuild_PhysicalTree()
{
	m_PhysicalTree = {};

	const auto search = Lower(m_PhysicalSearch.data());

	for (size_t index = 0; index < m_PhysicalAssets.size(); ++index)
	{
		const auto& asset = m_PhysicalAssets[index];

		if ((m_PhysicalSlot == 0) != (asset.kind == PHYSICAL_RESOURCE_KIND::MODEL))
		{
			continue;
		}

		if (!search.empty() && Lower(asset.assetId).find(search) == string::npos)
		{
			continue;
		}

		vector<string> segments;

		// 판단 1. std::filesystem::path(asset.assetId).parent_path()에는 개별 적용 대상이 들어 있다. segments.push_back 호출은
		// 그 목록에서 꺼낸 항목마다 수행한다.
		for (const auto& segment : std::filesystem::path(asset.assetId).parent_path())
		{
			segments.push_back(segment.string());
		}

		InsertResourceTree(m_PhysicalTree, segments, index);
	}

	FinalizeResourceTree(m_PhysicalTree);
}
NS_END
