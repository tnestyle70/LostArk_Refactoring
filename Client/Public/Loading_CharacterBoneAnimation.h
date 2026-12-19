#pragma once
#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Engine)
class CModel;
NS_END
NS_BEGIN(Client)
// All transforms are bone-local deltas in the installed skeleton's units.
// They never rewrite the extracted WModel or its native clip channels.
// BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render_Keys에서 position·scale 필드에 값을 기록한다.
// BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Read_Key에서 position·scale 값을 읽는다.
struct BONE_ANIMATION_KEY final
{
	uint32_t timeMs = 0u;
	float3_t position{};
	float4_t rotation{0.f, 0.f, 0.f, 1.f};
	float3_t scale{1.f, 1.f, 1.f};
};
// Loading_CharacterBoneAnimation.cpp의 AppendRestRelativePose에서 bone 필드에 값을 기록한다.
// BoneAnimationWorkbench.cpp의 KeyAt에서 keys 값을 읽는다.
struct BONE_ANIMATION_TRACK final
{
	string bone;
	vector<BONE_ANIMATION_KEY> keys;
};
// Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Parse에서 durationMs·id 필드에 값을 기록한다.
// Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Sample에서 durationMs·loop 값을 읽는다.
struct BONE_ANIMATION_SEGMENT final
{
	string id, sourceClip;
	uint32_t durationMs = 1000u, sourceStartMs = 0u;
	float playRate = 1.f;
	bool loop = false;
};
// Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Parse에서 durationMs·name 필드에 값을 기록한다.
// BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render에서 durationMs·name 값을 읽는다.
struct BONE_ANIMATION_CLIP final
{
	string name;
	uint32_t durationMs = 1000u;
	vector<BONE_ANIMATION_SEGMENT> segments;
	vector<BONE_ANIMATION_TRACK> tracks;
};
class CBoneAnimationDocument final
{
public:
	string asset;
	uint64_t skeletonHash = 0u;
	vector<BONE_ANIMATION_CLIP> clips;
	// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Load (반환값을 path에 저장)
	static std::filesystem::path Path(const string& asset);
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset (asset에 asset.pAssetName 전달)
	static bool Load_IntoModel(Engine::CModel& model, const string& asset, string& status);
	// 호출 위치 · Loading_BossValtan.cpp의 CLoading_BossValtan::Ensure_Prototypes
	static bool Load_PublishedValtan(Engine::CModel& model, string& status);
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Select
	bool Load(const string& asset, const Engine::CModel& model, string& status);
	// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Load
	bool Parse(const string& text, string& status);
	// 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Save (반환값을 text에 저장)
	string Serialize() const;
	// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Load
	// staged의 값을 출력 참조 output로 옮긴다.
	bool Compile(const Engine::CModel& model, vector<Engine::MODEL_ANIMATION_DATA>& output, string& status) const;
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	bool Install(Engine::CModel& model, string& status) const;
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	bool Save(Engine::CModel& model, string& status);
	// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Compile (clip에 clip.name 전달)
	// staged의 값을 출력 참조 output로 옮긴다.
	bool Sample(
		const Engine::CModel& model, const string& clip, float timeMs, vector<float4x4_t>& pose, string& status) const;
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render_Source
	bool Create_FromSourceRange(
		const Engine::CModel& model,
		const string& name,
		const string& source,
		uint32_t sourceStartMs,
		uint32_t sourceEndMs,
		float playRate,
		string& status);
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render_Source
	bool Create_HeldPose(
		const Engine::CModel& model,
		const string& name,
		const string& source,
		uint32_t sourceTimeMs,
		uint32_t durationMs,
		string& status);
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render_Source
	bool Create_AncientSeaFlightStudies(const Engine::CModel& model, string& status);
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	bool Retime_Clip(const Engine::CModel& model, const string& name, uint32_t durationMs, string& status);

private:
	string m_Baseline;
	bool m_Existed = false;
};
NS_END
