// 시퀀스의 추가 트랙을 읽고 저장하며 애니메이션 시간 변경과 임시 미리보기 문서를 동기화한다.

#include "EffectAuthoringSequencer.h"
#include "Client_StdDefines.h"
#include "EffectSequenceDataParser.h"
#include "DataJson.h"
#include "EffectEditingSession.h"
#include "Effect_Object.h"
#include <ostream>

NS_BEGIN(Client)

// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
// document의 "animationRows", "soundRows", "colliderRows" 필드를 읽는다.
bool CEffectAuthoringSequencer::Parse_AdditionalRows(
	const DATA_JSON_VALUE& document,
	const uint32_t version,
	vector<CLIP>& animations,
	bool& customAnimation,
	vector<SOUND_ROW>& sounds,
	vector<COLLIDER_ROW>& colliders)
{
	animations.clear();
	sounds.clear();
	colliders.clear();
	customAnimation = false;

	if (version < 4u)
	{
		return true;
	}

	const auto* animationValues = document.Find("animationRows");
	const auto* soundValues = document.Find("soundRows");
	const auto* colliderValues = document.Find("colliderRows");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 animationValues의 JSON 형식을 먼저 확인한다.
	if (!CEffectSequenceDataParser::Read_Bool(document, "customAnimation", customAnimation) || !animationValues ||
		!animationValues->Is_Array() || animationValues->Get_Array().size() > MAX_TRACK_ROWS || !soundValues ||
		!soundValues->Is_Array() || soundValues->Get_Array().size() > MAX_TRACK_ROWS || !colliderValues ||
		!colliderValues->Is_Array() || colliderValues->Get_Array().size() > MAX_TRACK_ROWS ||
		(!customAnimation && !animationValues->Get_Array().empty()))
	{
		m_Status = "Invalid v4 track arrays or custom animation mode; current timeline preserved.";
		return false;
	}

	// 판단 2. animations에 넣을 값은 animationValues->Get_Array()의 각 항목에서 가져온다.
	for (const auto& value : animationValues->Get_Array())
	{
		CLIP row;
		double rate = 0.0;

		// 판단 2-1. 애니메이션 행에는 대상 멤버·클립과 타임라인 창, 원본 재생 범위·속도·반복·음소거가 함께 필요하다.
		// 누락되면 현재 타임라인을 유지하며 읽기를 중단한다.
		if (!CEffectSequenceDataParser::Read_Text(value, "occurrenceId", row.id) ||
			!CEffectSequenceDataParser::Read_Text(value, "displayName", row.label) ||
			!CEffectSequenceDataParser::Read_Text(value, "memberId", row.memberId) ||
			!CEffectSequenceDataParser::Read_Text(value, "clipName", row.clipName) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "startMs", row.startMs) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "durationMs", row.durationMs) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "sourceStartMs", row.sourceStartMs) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "sourcePlayMs", row.sourcePlayMs) ||
			!CEffectSequenceDataParser::Read_Number(value, "playRate", rate) || rate <= 0.0 || rate > 1000.0 ||
			!CEffectSequenceDataParser::Read_Bool(value, "loop", row.loop) ||
			!CEffectSequenceDataParser::Read_Bool(value, "muted", row.muted))
		{
			m_Status = "Invalid Animation occurrence; current timeline preserved.";
			return false;
		}

		row.playRate = static_cast<float>(rate);
		animations.push_back(std::move(row));
	}

	for (const auto& value : soundValues->Get_Array())
	{
		SOUND_ROW row;
		double volume = 0.0;

		if (!CEffectSequenceDataParser::Read_Text(value, "occurrenceId", row.id) ||
			!CEffectSequenceDataParser::Read_Text(value, "displayName", row.label) ||
			!CEffectSequenceDataParser::Read_Text(value, "assetId", row.assetId) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "startMs", row.startMs) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "durationMs", row.durationMs) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "sourceStartMs", row.sourceStartMs) ||
			!CEffectSequenceDataParser::Read_Number(value, "volume", volume) || std::abs(volume) > 1000.0 ||
			!CEffectSequenceDataParser::Read_Bool(value, "muted", row.muted))
		{
			m_Status = "Invalid Sound occurrence; current timeline preserved.";
			return false;
		}

		row.volume = static_cast<float>(volume);
		sounds.push_back(std::move(row));
	}

	// 판단 3. colliderValues->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& value : colliderValues->Get_Array())
	{
		COLLIDER_ROW row;
		string kind;
		const auto* resource = value.Find("resource");

		// 판단 3-1. 충돌 발생의 시간·부착 슬롯·변환과 리소스의 형상·크기·반각을 같이 읽는다.
		// 한쪽만 해석된 경우 기존 타임라인에 부분 반영하지 않는다.
		if (!CEffectSequenceDataParser::Read_Text(value, "occurrenceId", row.id) ||
			!CEffectSequenceDataParser::Read_Text(value, "displayName", row.label) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "startMs", row.startMs) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "durationMs", row.durationMs) ||
			!CEffectSequenceDataParser::Read_Vector(value, "offset", row.offset) ||
			!CEffectSequenceDataParser::Read_Vector(value, "rotationDegrees", row.rotation) ||
			!CEffectSequenceDataParser::Read_Vector(value, "scale", row.scale) ||
			!CEffectSequenceDataParser::Read_Text(value, "anchorSlotId", row.anchorSlotId) ||
			!CEffectSequenceDataParser::Read_Bool(value, "muted", row.muted) ||
			!CEffectSequenceDataParser::Read_Bool(value, "debugRender", row.debugRender) || !resource ||
			!resource->Is_Object() ||
			!CEffectSequenceDataParser::Read_Text(*resource, "resourceId", row.resource.strResourceId) ||
			!CEffectSequenceDataParser::Read_Text(*resource, "displayName", row.resource.strDisplayName) ||
			!CEffectSequenceDataParser::Read_Text(*resource, "kind", kind) || kind != "COLLIDER" ||
			!CEffectSequenceDataParser::Read_Text(*resource, "assetId", row.resource.strAssetId) ||
			!CEffectSequenceDataParser::Read_Text(*resource, "resourceKind", row.resource.strResourceKind) ||
			!CEffectSequenceDataParser::Read_Text(*resource, "defaultAnchorKind", row.resource.strDefaultAnchorKind) ||
			!CEffectSequenceDataParser::Read_Unsigned(*resource, "durationMs", row.resource.iDurationMs) ||
			!CEffectSequenceDataParser::Read_Text(*resource, "shape", row.resource.Collider.strShape) ||
			!CEffectSequenceDataParser::Read_Text(*resource, "colliderKind", row.resource.Collider.strColliderKind) ||
			!CEffectSequenceDataParser::Read_Vector(*resource, "halfExtents", row.resource.Collider.HalfExtents) ||
			!CEffectSequenceDataParser::Read_Number(*resource, "radiusM", row.resource.Collider.fRadiusM) ||
			!CEffectSequenceDataParser::Read_Number(
				*resource,
				"halfAngleDegrees",
				row.resource.Collider.fHalfAngleDegrees))
		{
			m_Status = "Invalid Collider occurrence or resource; current timeline preserved.";
			return false;
		}

		row.resource.eKind = KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
		colliders.push_back(std::move(row));
	}

	return Validate_AnimationRows(animations) && Validate_SoundRows(sounds) && Validate_ColliderRows(colliders);
}

// 저장할 문자열마다 같은 JSON 이스케이프 규칙을 적용한다.
static void Write_QuotedText(std::ostream& out, const string& value)
{
	out << '"' << CDataJson::Escape(value) << '"';
}

// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence
// 출력 문서에 customAnimation, animationRows, occurrenceId 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
void CEffectAuthoringSequencer::Write_AdditionalRows(std::ostream& out) const
{
	// 판단 1. 편집 트랙의 실수값은 다시 읽을 때 원래 double을 복원할 수 있는 정밀도로 쓴다. 작은 이동·충돌 범위가 저장할 때마다 반올림되는 것을 막는다.
	const auto precision = out.precision(numeric_limits<double>::max_digits10);
	out << ",\n  \"customAnimation\": " << (m_CustomAnimation ? "true" : "false") << ",\n  \"animationRows\": [";

	for (size_t i = 0u; i < m_AnimationRows.size(); ++i)
	{
		const auto& row = m_AnimationRows[i];
		out << (i ? ",\n" : "\n") << "    {\"occurrenceId\": ";
		Write_QuotedText(out, row.id);
		out << ", \"displayName\": ";
		Write_QuotedText(out, row.label);
		out << ", \"memberId\": ";
		Write_QuotedText(out, row.memberId);
		out << ", \"clipName\": ";
		Write_QuotedText(out, row.clipName);
		out << ", \"startMs\": " << row.startMs << ", \"durationMs\": " << row.durationMs
			<< ", \"sourceStartMs\": " << row.sourceStartMs << ", \"sourcePlayMs\": " << row.sourcePlayMs
			<< ", \"playRate\": " << row.playRate << ", \"loop\": " << (row.loop ? "true" : "false")
			<< ", \"muted\": " << (row.muted ? "true" : "false") << '}';
	}

	out << "\n  ],\n  \"soundRows\": [";

	for (size_t i = 0u; i < m_Sounds.size(); ++i)
	{
		const auto& row = m_Sounds[i];
		out << (i ? ",\n" : "\n") << "    {\"occurrenceId\": ";
		Write_QuotedText(out, row.id);
		out << ", \"displayName\": ";
		Write_QuotedText(out, row.label);
		out << ", \"assetId\": ";
		Write_QuotedText(out, row.assetId);
		out << ", \"startMs\": " << row.startMs << ", \"durationMs\": " << row.durationMs
			<< ", \"sourceStartMs\": " << row.sourceStartMs << ", \"volume\": " << row.volume
			<< ", \"muted\": " << (row.muted ? "true" : "false") << '}';
	}

	out << "\n  ],\n  \"colliderRows\": [";

	for (size_t i = 0u; i < m_Colliders.size(); ++i)
	{
		const auto& row = m_Colliders[i];
		const auto& resource = row.resource;
		out << (i ? ",\n" : "\n") << "    {\"occurrenceId\": ";
		Write_QuotedText(out, row.id);
		out << ", \"displayName\": ";
		Write_QuotedText(out, row.label);
		out << ", \"startMs\": " << row.startMs << ", \"durationMs\": " << row.durationMs << ", \"offset\": ";
		CEffectSequenceDataParser::Write_Vector(out, row.offset);
		out << ", \"rotationDegrees\": ";
		CEffectSequenceDataParser::Write_Vector(out, row.rotation);
		out << ", \"scale\": ";
		CEffectSequenceDataParser::Write_Vector(out, row.scale);
		out << ", \"anchorSlotId\": ";
		Write_QuotedText(out, row.anchorSlotId);
		out << ", \"muted\": " << (row.muted ? "true" : "false")
			<< ", \"debugRender\": " << (row.debugRender ? "true" : "false");
		out << ", \"resource\": {\"resourceId\": ";
		Write_QuotedText(out, resource.strResourceId);
		out << ", \"displayName\": ";
		Write_QuotedText(out, resource.strDisplayName);
		out << ", \"kind\": \"COLLIDER\", \"assetId\": ";
		Write_QuotedText(out, resource.strAssetId);
		out << ", \"resourceKind\": ";
		Write_QuotedText(out, resource.strResourceKind);
		out << ", \"defaultAnchorKind\": ";
		Write_QuotedText(out, resource.strDefaultAnchorKind);
		out << ", \"durationMs\": " << resource.iDurationMs << ", \"shape\": ";
		Write_QuotedText(out, resource.Collider.strShape);
		out << ", \"colliderKind\": ";
		Write_QuotedText(out, resource.Collider.strColliderKind);
		out << ", \"halfExtents\": [" << resource.Collider.HalfExtents[0] << ", " << resource.Collider.HalfExtents[1]
			<< ", " << resource.Collider.HalfExtents[2] << "], \"radiusM\": " << resource.Collider.fRadiusM
			<< ", \"halfAngleDegrees\": " << resource.Collider.fHalfAngleDegrees << "}}";
	}

	out << "\n  ]";
	out.precision(precision);
}

// 클립의 시간이 바뀌면 기존 본 이력과 이전 표본을 함께 버린다. 원본 리소스는 유지한다.
void CEffectAuthoringSequencer::Reset_RowTiming(EFFECT_ROW& row)
{
	row.history.reset();
	row.anchorHistory.reset();
	row.recordedAge = -1.f;
	row.playback.Reset_Sample();

	if (row.v2)
	{
		CEffectV2Runtime::Stop_Group(row.v2);
		row.v2 = 0u;
	}
}

bool CEffectAuthoringSequencer::Refresh_AnimationTiming()
{
	const auto clock = ClockMs();
	const bool active = m_Active;
	const bool paused = m_Paused;

	for (auto& row : m_Effects)
	{
		Reset_RowTiming(row);
	}

	if (m_Transient)
	{
		Reset_RowTiming(*m_Transient);
	}

	m_Dirty = true;

	if (!active)
	{
		return true;
	}

	// 판단 1. 이펙트만 미리 보는 경우 아직 모델의 재생 시계를 획득하지 않았을 수 있다.
	if (!Begin_Model())
	{
		return false;
	}

	if (!Seek(clock))
	{
		return false;
	}

	Pause(paused);
	m_SkipNextPlaybackDelta = true;

	return true;
}

// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append
bool CEffectAuthoringSequencer::Commit_TransientPreview()
{
	if (!m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	// 판단 1. m_Transient의 멤버 previewElementIds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Transient)
	{
		return true;
	}

	if (m_KoukuEffectPreview)
	{
		m_Status =
			"Stop the player-anchor preview before appending to the saved sequence. Choose that sequence's own anchor.";
		return false;
	}

	if (!m_Transient->previewElementIds.empty())
	{
		m_Status =
			"Element preview cannot become a saved sequence row. Stop it or preview the whole document before appending.";
		return false;
	}

	if (m_Effects.size() >= MAX_TRACK_ROWS)
	{
		m_Status = "The sequence already has 256 Effect rows.";
		return false;
	}

	auto cameras = m_CameraRows;

	// 판단 2. cameras에 넣을 값은 m_TransientCameraRows의 각 항목에서 가져온다.
	for (auto row : m_TransientCameraRows)
	{
		row.id = CEffectEditingSession::New_Id("camera.row.");
		row.cue.strCueId = row.id;
		cameras.push_back(std::move(row));
	}

	if (!Validate_CameraRows(cameras))
	{
		return false;
	}

	auto animations = m_AnimationRows;

	if (!m_TransientAnimationRows.empty())
	{
		// 판단 3. 암묵적으로 연결된 제품 시퀀스는 읽기 전용이다. 이미 저장된 이펙트
		// 행을 제어하는 시퀀스를 클립 로컬 복구 구간으로 바꾸지 않는다.
		if (!m_CustomAnimation && !m_Effects.empty())
		{
			m_Status =
				"Recovery animation conflicts with the saved Product arrangement. Load its recovery sequence separately.";
			return false;
		}

		for (auto animation : m_TransientAnimationRows)
		{
			animation.id = CEffectEditingSession::New_Id("animation.occurrence.");
			animations.push_back(std::move(animation));
		}

		if (!Validate_AnimationRows(animations))
		{
			return false;
		}
	}

	TIMELINE_EDIT edit(*this);
	auto row = std::move(*m_Transient);
	row.id = CEffectEditingSession::New_Id("effect.occurrence.");
	Select_TimelineRow(row.screenPost ? TRACK_KIND::SCREEN_POST : TRACK_KIND::EFFECT, row.id);
	m_Effects.push_back(std::move(row));
	m_CameraRows = std::move(cameras);

	if (!m_TransientAnimationRows.empty())
	{
		m_AnimationRows = std::move(animations);
		m_CustomAnimation = true;
	}

	m_Transient.reset();
	m_TransientCameraRows.clear();
	m_TransientAnimationRows.clear();
	m_SelectedCamera.clear();
	m_Dirty = true;
	m_Status = "Preview, recovery animation and camera rows appended. Save sequence preserves this arrangement.";

	return true;
}

NS_END
