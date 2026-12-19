#pragma once

#include "Client_StdDefines.h"
#include "DataJson.h"
#include "EffectCameraRow.h"

NS_BEGIN(Client)

// Effect_Presentation.cpp의 Stage_ProductCamera에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECOVERY_CAMERA_DOCUMENT final
{
	DATA_JSON_VALUE document;
	string asset, sequence;
	uint32_t version = 0u, durationMs = 0u;
	vector<EFFECT_CAMERA_ROW> rows;
	vector<string> localOnlyElementIds;
	bool exists = false;
};

// 리소스 목록은 원본 문서·cut의 두 ID를 함께 보관한다. 같은 cut 이름이 full/clip
// recovery에 중복되어도 저장 owner를 혼동하지 않으며 목록 조회는 파일을 쓰지 않는다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources에서 참조하는 자료형이다.
struct EFFECT_RECOVERY_CAMERA_RESOURCE final
{
	string effectId, assetName, sequenceId;
	EFFECT_CAMERA_ROW camera;
};

// Shared value parsing/sampling. Camera ownership remains with each real caller.
class CEffectRecoveryCamera final
{
public:
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Read_RecoveryCameras (effectId에 key.strStableId 전달)
	static bool Load(
		const string& effectId,
		EFFECT_RECOVERY_CAMERA_DOCUMENT& out,
		string& error,
		const std::filesystem::path* capturedAuthoredPath = nullptr);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources (error에 m_CameraPanel.inventoryStatus 전달)
	static bool Read_Inventory(vector<EFFECT_RECOVERY_CAMERA_RESOURCE>& out, string& error);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Camera.cpp의 CKoukuSaydonActionWorkbench::Render_RecoveryCameraActions (effectId에 source.strAssetId 전달)
	static bool Load_Resource(const string& effectId, const string& cameraId, EFFECT_CAMERA_ROW& out, string& error);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Import_RecoveryCameraShot (out에 shot.CameraTrack 전달)
	static bool Build_WorldCue(
		const EFFECT_CAMERA_ROW& row,
		const float4x4_t& root,
		float aspect,
		VALTAN_CINEMATIC_CAMERA_CUE& out,
		string& error);
	static bool Parse_Document(
		const string& effectId, const DATA_JSON_VALUE& document, EFFECT_RECOVERY_CAMERA_DOCUMENT& out, string& error);
	// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_CameraWindow
	static DATA_JSON_VALUE Write_Row(
		const EFFECT_CAMERA_ROW& row, const DATA_JSON_VALUE* baseline = nullptr, bool authoringProvenance = false);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
	static void Restore_AuthoringProvenance(
		vector<EFFECT_CAMERA_ROW>& rows, const vector<EFFECT_CAMERA_ROW>& admittedProjection);
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 ParsePhase (out에 phase.cameras 전달)
	static bool Parse(const DATA_JSON_VALUE& document, bool required, vector<EFFECT_CAMERA_ROW>& out, string& error);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Validate_CameraRows
	static bool Validate(const vector<EFFECT_CAMERA_ROW>& rows, string& error);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Sample_Camera
	static bool Sample(
		const EFFECT_CAMERA_ROW& row,
		uint32_t clockMs,
		const float4x4_t& root,
		float aspect,
		VALTAN_CINEMATIC_CAMERA_POSE& pose,
		float3_t& up,
		string& error);
};
NS_END
