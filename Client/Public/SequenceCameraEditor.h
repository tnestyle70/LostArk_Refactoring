#pragma once

#include "Client_StdDefines.h"

// 시퀀서 카메라 키의 선택·편집 상태와 시간·자세·구간 이동을 처리하는 공용 편집 계약을 정의한다.

#include "EffectRecoveryCamera.h"

NS_BEGIN(Client)

// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Process_HistoryRequest에서 selectedKeyId 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Capture_HistorySelection에서 selectedKeyId 값을 읽는다.
struct SEQUENCE_CAMERA_EDITOR_STATE final
{
	string selectedKeyId;
	float framesPerSecond = 30.f;
	uint32_t rangeStartMs = 0u, rangeEndMs = 0u;
	float3_t rangeOffset{};
	string validationStatus;
};

// EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_RecoveryCameraTool에서 seekLocalMs 값을 읽는다.
struct SEQUENCE_CAMERA_EDITOR_RESULT final
{
	bool changed = false;
	optional<uint32_t> seekLocalMs;
};

// 소유한 장면의 카메라가 편집 기준으로 바뀔 수 있을 때만 자세를 반환한다.
class ISequenceCameraSource
{
public:
	virtual bool Capture_FreeCamera(VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status) = 0;

protected:
	~ISequenceCameraSource() = default;
};

class CSequenceCameraEditor final
{
public:
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_RecoveryCameraTool (반환값을 edit에 저장)
	static SEQUENCE_CAMERA_EDITOR_RESULT Render(
		EFFECT_CAMERA_ROW& row,
		SEQUENCE_CAMERA_EDITOR_STATE& state,
		uint32_t cursorLocalMs,
		ISequenceCameraSource* source = nullptr);
	// Pose uses the row coordinate frame; time, lens and interpolation stay authored.
	static bool Set_KeyPose(
		EFFECT_CAMERA_ROW& row, const string& keyId, const VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status);
	static bool Set_KeyTime(EFFECT_CAMERA_ROW& row, const string& keyId, uint32_t timeMs);
	static bool Add_Key(EFFECT_CAMERA_ROW& row, uint32_t timeMs, string& selectedKeyId);
	static bool Delete_Key(EFFECT_CAMERA_ROW& row, const string& keyId);
	static bool Offset_Range(EFFECT_CAMERA_ROW& row, uint32_t firstMs, uint32_t lastMs, const float3_t& offset);
};

NS_END
