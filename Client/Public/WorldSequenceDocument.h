#pragma once

// 월드 시퀀스 문서의 배치와 트랙을 읽고 편집한 결과를 검증해 저장한다.

#include "DataJsonFwd.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "WorldObjectDataFormat.h"

NS_BEGIN(Engine)
struct MODEL_MATERIAL_OVERRIDE;
struct MODEL_SOURCE_CHARACTER_PARAMETERS;

NS_END

NS_BEGIN(Client)

// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_AreaLoad에서 참조하는 자료형이다.
struct WORLD_SEQUENCE_PLACEMENT_INFO
{
	float3_t signedScale = float3_t(1.f, 1.f, 1.f);
	bool_t sequenceTargetSupported = true;
};

using WORLD_SEQUENCE_PLACEMENT_MAP = unordered_map<uint64_t, WORLD_SEQUENCE_PLACEMENT_INFO>;

// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_AreaLoad에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_DEPLOY_INFO
{
	bool_t animationTargetSupported = false;
	vector<string> animationClips;
};

using WORLD_SEQUENCE_DEPLOY_MAP = unordered_map<uint64_t, WORLD_SEQUENCE_DEPLOY_INFO>;

// Process-local clipboard values; no runtime handles or source document pointers.
// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Capture_ObjectBundle에서 지역 선언에 쓰고, CWorldSequenceDocument::Paste_ObjectBundle에서 매개변수로 받는다.
struct WORLD_SEQUENCE_OBJECT_BUNDLE
{
	WORLD_SEQUENCE_OBJECT_RESOURCE resource;
	vector<string> rootMotionIds;
	vector<WORLD_SEQUENCE_TEMPLATE> templates;
	vector<WORLD_SEQUENCE_INSTANCE> instances;
};

// WorldObjectTool.cpp의 CWorldObjectTool::Paste_CompositionObject에서 지역 선언에 쓰고, WorldSequenceDocument.cpp의 CWorldSequenceDocument::Paste_ObjectBundle에서 매개변수로 받는다.
struct WORLD_SEQUENCE_PASTE_RESULT
{
	string objectId;
	vector<string> rootMotionIds;
	vector<string> instanceIds;
};

class CWorldSequenceDocument final
{
public:
	static constexpr uint32_t MAX_TEMPLATE_COUNT = 512;
	static constexpr uint32_t MAX_INSTANCE_COUNT = 2048;
	static constexpr uint32_t MAX_TRACK_COUNT = 64;
	// Dense source Matinee curves retain their measured transform tolerance.
	// The existing 16 MiB document and aggregate track budgets still apply.
	static constexpr uint32_t MAX_KEY_COUNT = 4096;
	static constexpr uint32_t MAX_DURATION_MS = 600000;

public:
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_AreaLoad (availablePlacements에 staged->placements 전달)
	// 제품에서는 게시본을 실제 맵 배치와 대조한다. Load와 Load_Text는 저작 원문을 검증한다.
	bool_t Load_Runtime(
		const std::filesystem::path& path,
		const string& expectedAreaId,
		const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
		string& outStatus);
	bool_t Load(
		const std::filesystem::path& path,
		const string& expectedAreaId,
		const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
		string& outStatus);
	// Authoring drafts use exactly the same parser and validation as file loads.
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load
	bool_t Load_Text(
		string_view text,
		const string& expectedAreaId,
		const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
		string& outStatus);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
	bool_t Save(
		const std::filesystem::path& path,
		const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
		string& outStatus) const;
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Save
	bool_t Validate(
		const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
		string& outStatus) const;

	// 전체 문서 로드와 Movie의 실시간 행 편집이 같은 Transform 저장 계약을 검증한다.
	// Parse 실패 시 outTrack을 보존하며, slot 중복과 binding은 상위 문서가 검증한다.
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text
	// parsedTrack의 값을 출력 참조 outTrack로 옮긴다.
	static bool_t Parse_TransformTrack(
		const DATA_JSON_VALUE& trackValue, uint32_t durationMs, WORLD_SEQUENCE_TRACK& outTrack, string& outStatus);
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Validate
	static bool_t Validate_TransformTrack(const WORLD_SEQUENCE_TRACK& track, uint32_t durationMs, string& outStatus);

	// Also accepts unfinished model-less tool drafts; checks only organization.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_Object
	bool_t Validate_ObjectHierarchy(string& outStatus) const;

	// Empty selection captures every Motion of a model Object; otherwise include NEXT closure.
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Capture_CompositionObject
	// staged의 값을 출력 참조 outBundle로 옮긴다.
	bool_t Capture_ObjectBundle(
		const string& objectId,
		const vector<string>& selectedMotionIds,
		WORLD_SEQUENCE_OBJECT_BUNDLE& outBundle,
		string& outStatus) const;
	// Empty destination creates an Object. Existing destination retains its ID/name/parent.
	// Caller marks the document dirty once after success; failure leaves document/output intact.
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Paste_CompositionObject
	// result의 값을 출력 참조 outResult로 옮긴다.
	bool_t Paste_ObjectBundle(
		const WORLD_SEQUENCE_OBJECT_BUNDLE& bundle,
		const string& destinationObjectId,
		const string& newObjectName,
		const string& parentId,
		const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
		WORLD_SEQUENCE_PASTE_RESULT& outResult,
		string& outStatus);

	// Runtime projection keeps selected groups/aliases, model motion switches and NEXT closure.
	// The caller admits the resulting document through the same Validate path.
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Start_Phase
	// staged의 값을 출력 참조 out로 옮긴다.
	bool_t Build_PlaybackSubset(const vector<string>& roots, CWorldSequenceDocument& out, string& status) const;

	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Clear
	void Reset_Empty(const string& areaId);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Mark_Dirty
	void Touch();

	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play (sequenceId에 instance->templateId 전달)
	WORLD_SEQUENCE_TEMPLATE* Find_Template(const string& sequenceId);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::SpanMs (sequenceId에 instance->templateId 전달)
	const WORLD_SEQUENCE_TEMPLATE* Find_Template(const string& sequenceId) const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail (instanceId에 instance->nextMotionId 전달)
	WORLD_SEQUENCE_INSTANCE* Find_Instance(const string& instanceId);
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Validate (instanceId에 object.sequenceInstanceId 전달)
	const WORLD_SEQUENCE_INSTANCE* Find_Instance(const string& instanceId) const;
	// 대표 호출 위치 · WorldSequenceToolPanel.h의 CWorldSequenceToolPanel::Has_SameDocument (other에 other.m_Document 전달)
	bool_t Is_Equivalent(const CWorldSequenceDocument& other) const;
	// Stage and validate before replacing one template. Failure preserves the document.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Resize_Stage
	bool_t Resize_TimelineDuration(
		const string& sequenceId,
		uint32_t durationMs,
		uint32_t requiredAnimationEndMs,
		const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
		string& outStatus);
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_ObjectEffects 내부 호출 객체
	static bool_t Try_EffectTimeScale(
		const WORLD_SEQUENCE_EFFECT_TRACK& effect, f32_t sourceDurationSeconds, f32_t& outScale);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Duplicate_TimelineBox
	bool_t Duplicate_TimelineBox(
		const string& sequenceId,
		bool animation,
		size_t index,
		const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
		size_t& outIndex,
		string& outStatus);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Duplicate_ColliderTrack
	bool_t Duplicate_ColliderTrack(
		const string& sequenceId,
		size_t index,
		const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
		size_t& outIndex,
		string& outStatus);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_Object (folderId에 resource.objectId 전달)
	WORLD_SEQUENCE_OBJECT_FOLDER* Find_ObjectFolder(const string& folderId);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Resource_Label
	const WORLD_SEQUENCE_OBJECT_FOLDER* Find_ObjectFolder(const string& folderId) const;
	// 소유 객체의 m_ObjectFolders에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	vector<WORLD_SEQUENCE_OBJECT_FOLDER>& Get_ObjectFolders() noexcept;
	// 소유 객체의 m_ObjectFolders에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<WORLD_SEQUENCE_OBJECT_FOLDER>& Get_ObjectFolders() const noexcept
	{
		return m_ObjectFolders;
	}
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects (objectId에 binding.targetId 전달)
	WORLD_SEQUENCE_OBJECT_RESOURCE* Find_ObjectResource(const string& objectId);
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Validate (objectId에 binding.targetId 전달)
	const WORLD_SEQUENCE_OBJECT_RESOURCE* Find_ObjectResource(const string& objectId) const;
	// 소유 객체의 m_ObjectResources에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	vector<WORLD_SEQUENCE_OBJECT_RESOURCE>& Get_ObjectResources() noexcept;
	// 소유 객체의 m_ObjectResources에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<WORLD_SEQUENCE_OBJECT_RESOURCE>& Get_ObjectResources() const noexcept
	{
		return m_ObjectResources;
	}

	// 소유 객체의 m_AreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClassSelectionPresentation::Begin_Authoring(ClassSelectionPresentation_Authoring.cpp)
	const string& Get_AreaId() const noexcept
	{
		return m_AreaId;
	}
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Apply_HistoryState
	// 이 객체에 저장된 m_iRevision 값을 반환한다.
	uint32_t Get_Revision() const noexcept
	{
		return m_iRevision;
	}
	// 소유 객체의 m_Templates에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	vector<WORLD_SEQUENCE_TEMPLATE>& Get_Templates() noexcept;
	// 소유 객체의 m_Templates에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<WORLD_SEQUENCE_TEMPLATE>& Get_Templates() const noexcept
	{
		return m_Templates;
	}
	// 소유 객체의 m_Instances에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	vector<WORLD_SEQUENCE_INSTANCE>& Get_Instances() noexcept;
	// 소유 객체의 m_Instances에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<WORLD_SEQUENCE_INSTANCE>& Get_Instances() const noexcept
	{
		return m_Instances;
	}

	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects
	// staged의 값을 출력 참조 out로 옮긴다.
	static bool_t Try_SampleMaterialParameters(
		const WORLD_SEQUENCE_MATERIAL_PROFILE& profile,
		const WORLD_SEQUENCE_MATERIAL_TRACK& track,
		f32_t timeMs,
		Engine::MODEL_SOURCE_CHARACTER_PARAMETERS& out);

	// 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
	// Validate_MaterialProfile에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Is_ValidMaterialProfile(const WORLD_SEQUENCE_MATERIAL_PROFILE& profile);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Prepare_ObjectResources (resourceRoot에 load.assetRoot 전달)
	// staged의 값을 출력 참조 out로 옮긴다.
	static bool_t Build_MaterialOverride(
		const WORLD_SEQUENCE_MATERIAL_PROFILE& profile,
		const std::filesystem::path& resourceRoot,
		Engine::MODEL_MATERIAL_OVERRIDE& out);

	// Shared by visible Object pose, Effect socket history and Deploy pose.
	// Native-range or non-finite failure leaves outTicks unchanged.
	// 대표 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Sample
	static bool_t Try_SampleAnimationTicks(
		const WORLD_SEQUENCE_ANIMATION_TRACK& track,
		f32_t localMs,
		f32_t windowEndMs,
		f32_t ticksPerSecond,
		f32_t durationTicks,
		f32_t& outTicks);

	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Save
	static const char_t* Interpolation_ToString(WORLD_SEQUENCE_INTERPOLATION interpolation);
	// 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text (outInterpolation에 parsedTemplate.interpolation 전달)
	static bool_t Try_ParseInterpolation(const string& value, WORLD_SEQUENCE_INTERPOLATION& outInterpolation);
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Save
	static const char_t* TargetKind_ToString(WORLD_SEQUENCE_TARGET_KIND targetKind);
	// 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text (outTargetKind에 parsedBinding.targetKind 전달)
	static bool_t Try_ParseTargetKind(const string& value, WORLD_SEQUENCE_TARGET_KIND& outTargetKind);
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Save
	static const char_t* MotionEnd_ToString(WORLD_SEQUENCE_MOTION_END motionEnd);
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text (outMotionEnd에 parsedInstance.motionEnd 전달)
	static bool_t Try_ParseMotionEnd(const string& value, WORLD_SEQUENCE_MOTION_END& outMotionEnd);
	// 대표 호출 위치 · WorldSequenceDocument.cpp의 CWorldSequenceDocument::Validate (value에 object.objectId 전달)
	static bool_t Is_ValidStableId(const string& value);

private:
	bool_t Load_Root(
		const DATA_JSON_VALUE& root,
		const string& expectedAreaId,
		const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
		const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
		string& outStatus);

private:
	string m_AreaId;
	uint32_t m_iRevision = 1;
	vector<WORLD_SEQUENCE_TEMPLATE> m_Templates;
	vector<WORLD_SEQUENCE_INSTANCE> m_Instances;
	vector<WORLD_SEQUENCE_OBJECT_RESOURCE> m_ObjectResources;
	vector<WORLD_SEQUENCE_OBJECT_FOLDER> m_ObjectFolders;
};

NS_END
