#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Engine)
class DATA_JSON_VALUE;
NS_END

NS_BEGIN(Client)

enum class MAP_EFFECT_PRESENTATION_KIND
{
	DEPLOY_SURFACE_OVERLAY,
	EFFECT_DOCUMENT,
	END
};

enum class MAP_EFFECT_ORIENTATION_POLICY
{
	WORLD,
	CAMERA_FACING_WORLD,
	END
};

enum class MAP_EFFECT_ACTIVATION_POLICY
{
	LEVEL_ACTIVE,
	SERVER_PATTERN_WINDOW,
	SERVER_PICKUP,
	END
};

enum class MAP_EFFECT_PLAYBACK_POLICY
{
	LOCAL_LOOP,
	SOURCE_LOOP,
	SOURCE_ONCE,
	SERVER_CLOCK_SAMPLE,
	END
};

// MapEffectDocument.cpp의 CMapEffectDocument::Parse에서 effectTimelineOffsetMs 값을 읽는다.
struct MAP_EFFECT_ACTIVATION_WINDOW final
{
	// MAP_EFFECT_ACTIVATION_WINDOW의 patternId·stageId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const MAP_EFFECT_ACTIVATION_WINDOW&) const = default;
	string patternId;
	string stageId;
	uint32_t effectTimelineOffsetMs = 0u;
};

// MapEffectDocument.cpp의 CMapEffectDocument::Serialize에서 지역 선언에 쓰는 형식이다.
struct MAP_EFFECT_SURFACE_OWNER final
{
	// MAP_EFFECT_SURFACE_OWNER의 groupId·placementId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const MAP_EFFECT_SURFACE_OWNER&) const = default;
	string groupId;
	uint64_t placementId = 0u;
};

// MapEffectDocument.cpp의 CMapEffectDocument::Parse에서 displayName·emissiveColor 필드에 값을 기록한다.
// MapEffectPlayer.cpp의 CMapEffectPlayer::Validate_AndStageSurfacePackets에서 emissiveColor·emissiveIntensity 값을 읽는다.
struct MAP_EFFECT_SURFACE_PRESENTATION final
{
	// 표면 이펙트의 독립 에셋·그리기 관련 값과 마스크 속성 등 표현을 구성하는 필드를 비교한다.
	bool operator==(const MAP_EFFECT_SURFACE_PRESENTATION& other) const
	{
		return independentEffectId == other.independentEffectId && displayName == other.displayName &&
			   owners == other.owners && visibleStates == other.visibleStates && materialIndex == other.materialIndex &&
			   emissiveIntensity == other.emissiveIntensity && emissiveColor.x == other.emissiveColor.x &&
			   emissiveColor.y == other.emissiveColor.y && emissiveColor.z == other.emissiveColor.z &&
			   emissiveColor.w == other.emissiveColor.w && maskPower == other.maskPower;
	}
	string independentEffectId;
	string displayName;
	vector<MAP_EFFECT_SURFACE_OWNER> owners;
	vector<string> visibleStates;
	uint32_t materialIndex = 0u;
	f32_t emissiveIntensity = 1.f;
	float4_t emissiveColor = {1.f, 1.f, 1.f, 1.f};
	f32_t maskPower = 1.f;
};

// Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanEtherPickupSection에서 fallDurationMs·wallGroupId 필드에 값을 기록한다.
// MapEffectDocument.h의 MAP_EFFECT_PICKUP::operator==에서 wallGroupId 값을 읽는다.
struct MAP_EFFECT_PICKUP final
{
	// 벽 그룹과 착지 위치, 획득 반지름 등 맵 획득 요소의 동작을 결정하는 필드를 비교한다.
	bool operator==(const MAP_EFFECT_PICKUP& other) const
	{
		return wallGroupId == other.wallGroupId && landingPosition.x == other.landingPosition.x &&
			   landingPosition.y == other.landingPosition.y && landingPosition.z == other.landingPosition.z &&
			   fallDurationMs == other.fallDurationMs && pickupRadiusM == other.pickupRadiusM;
	}
	string wallGroupId;
	float3_t landingPosition = {};
	uint32_t fallDurationMs = 1000u;
	f32_t pickupRadiusM = 1.f;
};

// Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_CreateStaticAreaWorldEffectDraft에서 activationPolicy·displayName 필드에 값을 기록한다.
// Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanEtherPickupSection에서 displayName·pickup 값을 읽는다.
struct MAP_EFFECT_WORLD_PRESENTATION final
{
	// 월드 이펙트의 독립 에셋과 표현·재생 정책이 같은지 구성 필드 단위로 비교한다.
	bool operator==(const MAP_EFFECT_WORLD_PRESENTATION& other) const
	{
		return independentEffectId == other.independentEffectId && displayName == other.displayName &&
			   placementId == other.placementId && effectAssetId == other.effectAssetId && pickup == other.pickup &&
			   position.x == other.position.x && position.y == other.position.y && position.z == other.position.z &&
			   rotationQuaternion.x == other.rotationQuaternion.x &&
			   rotationQuaternion.y == other.rotationQuaternion.y &&
			   rotationQuaternion.z == other.rotationQuaternion.z &&
			   rotationQuaternion.w == other.rotationQuaternion.w && scale.x == other.scale.x &&
			   scale.y == other.scale.y && scale.z == other.scale.z && orientationPolicy == other.orientationPolicy &&
			   activationPolicy == other.activationPolicy && activationSetId == other.activationSetId &&
			   activationWindows == other.activationWindows && maxDrawDistanceMeters == other.maxDrawDistanceMeters &&
			   playbackPolicy == other.playbackPolicy;
	}
	string independentEffectId;
	string displayName;
	string placementId;
	string effectAssetId;
	optional<MAP_EFFECT_PICKUP> pickup;
	float3_t position = {};
	float4_t rotationQuaternion = {0.f, 0.f, 0.f, 1.f};
	float3_t scale = {1.f, 1.f, 1.f};
	MAP_EFFECT_ORIENTATION_POLICY orientationPolicy = MAP_EFFECT_ORIENTATION_POLICY::WORLD;
	MAP_EFFECT_ACTIVATION_POLICY activationPolicy = MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE;
	string activationSetId;
	vector<MAP_EFFECT_ACTIVATION_WINDOW> activationWindows;
	// Zero preserves the legacy unlimited range; positive values are source meters.
	f32_t maxDrawDistanceMeters = 0.f;
	MAP_EFFECT_PLAYBACK_POLICY playbackPolicy = MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP;
};

/* Strict Area-owned projection for static surface presentation and world-root
   Effect instances.  A row is exactly one tagged kind; runtime pointers,
   prototype tags and vector indices are deliberately absent from the save
   contract. */
class CMapEffectDocument final
{
public:
	static constexpr size_t MAX_PRESENTATION_COUNT = 2048u;
	static constexpr size_t MAX_SURFACE_OWNER_COUNT = 256u;

public:
	// 대표 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation (expectedAreaId에 mapLevel->pMapAreaId 전달)
	bool_t Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus);
	// 제품은 게시본으로만 읽고 도구는 Load와 Parse로 편집 중인 원문을 읽는다.
	bool_t Load_Product(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus);
	// 대표 호출 위치 · MapEffectDocument.cpp의 CMapEffectDocument::Load
	bool_t Load_WithRawBaseline(
		const std::filesystem::path& path, const string& expectedAreaId, string& outRawBaseline, string& outStatus);
	// 대표 호출 위치 · MapEffectDocument.cpp의 CMapEffectDocument::Load_WithRawBaseline
	bool_t Parse(const string& text, const string& expectedAreaId, string& outStatus);
	// 대표 호출 위치 · MapEffectDocument.cpp의 CMapEffectDocument::Save_AtomicIfUnchanged (반환값을 canonical에 저장)
	string Serialize() const;
	/* Authoring CAS save. expectedRawBytes is the exact file byte sequence
	   captured by Load_WithRawBaseline, not a reserialized approximation. */
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_SavePublishValtanAreaStaticEffects
	bool_t Save_AtomicIfUnchanged(
		const std::filesystem::path& path, string_view expectedRawBytes, string& outStatus) const;
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_SavePublishValtanAreaStaticEffects (반환값을 rolledBack에 저장)
	static bool_t Restore_RawBytesAtomicIfUnchanged(
		const std::filesystem::path& path,
		const string& expectedAreaId,
		string_view replacementRawBytes,
		string_view expectedCurrentRawBytes,
		string& outStatus);
	// 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Clear
	void Clear();

	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_World
	// 현재 m_isReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_isReady;
	}
	// 소유 객체의 m_AreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapEffectPlayer::Commit_StagedDocument(MapEffectPlayer.cpp)
	const string& Get_AreaId() const
	{
		return m_AreaId;
	}
	// 소유 객체의 m_Surfaces에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool::Refresh_ValtanAreaStaticEffects(Effect_Tool_ValtanWorld.cpp)
	const vector<MAP_EFFECT_SURFACE_PRESENTATION>& Get_Surfaces() const
	{
		return m_Surfaces;
	}
	// 소유 객체의 m_WorldEffects에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool::Count_ProductCueMappings(Effect_Tool_DocumentIo.cpp)
	const vector<MAP_EFFECT_WORLD_PRESENTATION>& Get_WorldEffects() const
	{
		return m_WorldEffects;
	}
	const MAP_EFFECT_SURFACE_PRESENTATION* Find_Surface(const string& independentEffectId) const;
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanAreaStaticEffectSection (반환값을 row에 저장)
	MAP_EFFECT_SURFACE_PRESENTATION* Edit_Surface(const string& independentEffectId);
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Refresh_ValtanAreaStaticEffects (반환값을 pReloadedPlacement에 저장)
	const MAP_EFFECT_WORLD_PRESENTATION* Find_WorldEffect(const string& independentEffectId) const;
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanEtherPickupSection
	MAP_EFFECT_WORLD_PRESENTATION* Edit_WorldEffect(const string& independentEffectId);
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_CreateStaticAreaWorldEffectDraft
	bool_t Add_WorldEffectForAuthoring(const MAP_EFFECT_WORLD_PRESENTATION& presentation, string& outStatus);
	bool_t Semantically_Equals(const CMapEffectDocument& other) const;

private:
	bool_t Read_Document(const Engine::DATA_JSON_VALUE& root, const string& expectedAreaId, string& outStatus);

private:
	string m_AreaId;
	vector<MAP_EFFECT_SURFACE_PRESENTATION> m_Surfaces;
	vector<MAP_EFFECT_WORLD_PRESENTATION> m_WorldEffects;
	bool_t m_isReady = false;
};

NS_END
