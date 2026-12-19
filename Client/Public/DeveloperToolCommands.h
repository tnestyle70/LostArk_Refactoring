#pragma once
#include "Client_StdDefines.h"

NS_BEGIN(DirectX)
struct XMFLOAT4X4;
NS_END

NS_BEGIN(Client)

class CWorldSequenceDocument;
struct KOUKU_WORLD_ANIMATION_EDIT;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;
struct ANIMATION_MODEL_TARGET_VIEW;
enum class ANIMATION_BONE_TARGET : uint8_t;
enum class COMPOSITION_WORKBENCH_TARGET : uint8_t;

// 시퀀서와 각 워크벤치는 소유자인 개발 도구의 명령만 차용한다. 현재 레벨과 편집 대상은 실행할 때 조회한다.
class ISequencerAuthoringCommands
{
public:
	virtual bool Start_SequenceGate(string_view gate, string& status) = 0;
	virtual void Change_SequencerTarget(COMPOSITION_WORKBENCH_TARGET target) = 0;
	virtual bool Is_ServerPlaybackActive() = 0;

	// 쿠크 패턴과 시퀀스 문서는 같은 월드 이력과 모델 미리보기를 사용한다.
	virtual shared_ptr<const CWorldSequenceDocument> Capture_WorldAnimationHistory(bool prepare) = 0;
	virtual bool Restore_WorldAnimationHistory(
		const shared_ptr<const CWorldSequenceDocument>& expected,
		const shared_ptr<const CWorldSequenceDocument>& desired,
		string& status) = 0;
	virtual bool Edit_WorldAnimation(const KOUKU_WORLD_ANIMATION_EDIT& edit, string& status) = 0;
	virtual bool Save_WorldAnimation(string& status) = 0;
	virtual bool Resolve_PatternModel(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		ANIMATION_BONE_TARGET target,
		ANIMATION_MODEL_TARGET_VIEW& view) = 0;
	virtual bool Load_PatternModel(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status) = 0;
	virtual bool Check_LinkedCompositionSave(string& status) = 0;

	// 연결 문서를 저장하기 전에 미저장 편집을 확인한다.
	virtual bool Reload_LinkedComposition(bool publishPatterns, string& status) = 0;
	virtual void Open_CharacterEffectResource(const string& id) = 0;
	virtual bool Prepare_SequencePublish() = 0;

	// 패턴 편집으로 가져온 카메라는 작업이 취소되면 원래 상태로 되돌린다.
	virtual bool Preview_RecoveryCamera(const string& effectId, const string& cameraId, string& status) = 0;
	virtual bool Import_RecoveryCamera(
		const string& effectId,
		const string& cameraId,
		const string& patternId,
		const string& stageId,
		uint32_t remainingMs,
		string& cueId,
		uint32_t& durationMs,
		string& status) = 0;
	virtual void Rollback_RecoveryCamera(const string& cueId) = 0;
	virtual bool Play_RecoveryCameraPreview(
		const string& effectId, const string& cameraId, const DirectX::XMFLOAT4X4& root, string& status) = 0;

	// 캐릭터 선택 연출과 배경 편집은 활성 레벨에만 적용한다.
	virtual bool Play_SelectionMovie() = 0;
	virtual bool Open_MovieEffectEditor(const string& classId, bool loop, const string& assetId, string& status) = 0;
#ifdef _DEBUG
	virtual bool Open_ClassMovieBackground(const string& classId, const string& expectedAreaId, string& status) = 0;
#endif

protected:
	~ISequencerAuthoringCommands() = default;
};

// 저작 창은 Server 재생의 선택·실행만 요청한다. 편집 중인 문서나 앱 전체의 수명을 소유하지 않는다.
class IWorkbenchPlaybackCommands
{
public:
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Try_LocateValtanStage (patternId에 Pattern.strPatternId 전달)
	virtual bool Debug_SelectCompletePlayPattern(const string& patternId) = 0;
	virtual const string& Debug_GetSelectedCompletePlayPatternId() const = 0;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render
	virtual bool Debug_CompletePlaySelected(string& status) = 0;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Toolbar
	virtual bool Debug_OpenValtanPatternFlow(string& status) = 0;

protected:
	// IWorkbenchPlaybackCommands의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	~IWorkbenchPlaybackCommands() = default;
};

// Map과 World Scene 편집기가 동일 배치를 넘겨받을 때 기존 draft와 preview 정리를 승인하는 경계다.
struct WORLD_SEQUENCE_SUBTITLE_SAMPLE;
class IWorldAuthoringCommands
{
public:
	// 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
#ifdef _DEBUG
	virtual void Collect_MapPreviewSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& samples) const = 0;
#endif
	virtual bool Debug_PrepareMapToolAuthoring(string& status) = 0;
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Begin_Editing
	virtual bool Debug_PrepareWorldPlacementEditing(const string& areaId, string& status) = 0;
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	virtual bool Debug_OpenWorldObjectDetails(
		const string& areaId, uint64_t placementId, bool deploy, string& status) = 0;

protected:
	// IWorldAuthoringCommands의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	~IWorldAuthoringCommands() = default;
};
NS_END
