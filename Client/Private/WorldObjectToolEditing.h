#pragma once

#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "KoukuSaydonCompositionDocument.h"
#include "imgui.h"

NS_BEGIN(Client)

// CWorldObjectTool의 이동 모션 편집 상태다. 미리보기·저장 때 원본과 대조할 instance ID와 revision을 값으로 보관한다.
// WorldObjectTool.cpp의 WorldObjectToolEditing::ObjectTravel::Read에서 conversion·despawnAtEndpoint 필드에 값을 기록한다.
// WorldObjectTool.cpp의 CWorldObjectTool::Render_TravelEditor에서 conversion·despawnAtEndpoint 값을 읽는다.
struct WORLD_OBJECT_TRAVEL_DRAFT
{
	float3_t start{}, end{}, initialFacing{}, finalFacing{};
	float speed = 1.f;
	uint32_t lifetimeMs = 1000u;
	bool despawnAtEndpoint = false;
	bool conversion = false;
	string instanceId;
	uint32_t sourceRevision = 0u;
};
NS_END

// 월드 모션과 배치의 편집 후보를 만들고 연동된 파일 저장을 마친 뒤 편집 결과를 반영한다.
NS_BEGIN(Client::WorldObjectToolEditing)
inline constexpr const char* AREA_ID = "LV_LUT_MIDNIGHTC_ED";

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows
bool Has_ObjectTransformKeys(const WORLD_SEQUENCE_TRACK& track);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
void Append_ObjectTimelineLabels(const WORLD_SEQUENCE_TEMPLATE& sequence, vector<string>& labels);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence (반환값을 labelWidth에 저장)
float ObjectTimelineLabelWidth(const vector<string>& labels);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows (rowHeight에 metrics.laneHeight 전달)
// origin의 x·y 값을 입력으로 사용한다.
bool Draw_ObjectTrackFold(
	const char* id,
	const ImVec2 origin,
	const float labelWidth,
	const float rowHeight,
	const char* label,
	bool& open,
	const ImU32 color,
	const bool selected = false);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
bool ReadSource(const std::filesystem::path& path, string& bytes, string& status, const bool optional = false);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_KeyEditor (text에 native.clipName 전달)
string Lower(string text);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
bool EditText(const char* label, string& value, const size_t maxBytes = 128);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
bool EditUInt(const char* label, uint32_t& value, const int maximum, const int minimum = 0);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
const char* MotionEndLabel(const Client::WORLD_SEQUENCE_MOTION_END motionEnd);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_KeyEditor (q에 selected.rotationQuaternion 전달)
float3_t QuaternionEuler(const float4_t& q);

NS_BEGIN(ObjectTravel)
// 호출 위치 · WorldObjectTool.cpp의 WorldObjectToolEditing::ObjectTravel::Read (a에 motion.acceleration 전달)
bool Near(const float3_t& a, const float3_t& b);

// 호출 위치 · WorldObjectTool.cpp의 WorldObjectToolEditing::ObjectTravel::Read (a에 first.rotationQuaternion 전달)
bool SameRotation(const float4_t& a, const float4_t& b);

// 대표 호출 위치 · WorldObjectTool.cpp의 WorldObjectToolEditing::ObjectTravel::Arrival (v에 edit.start 전달)
bool Bounded(const float3_t& v);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_TravelEditor (a에 edit.start 전달)
// XMVectorGetX에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
float Distance(const float3_t& a, const float3_t& b);

// 호출 위치 · WorldObjectTool.cpp의 WorldObjectToolEditing::ObjectTravel::Build (degrees에 edit.initialFacing 전달)
float4_t Facing(const float3_t& degrees);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_TravelEditor (반환값을 valid에 저장)
bool Arrival(const WORLD_OBJECT_TRAVEL_DRAFT& edit, uint32_t& arrival, string& status);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
// candidate의 값을 출력 참조 output로 옮긴다.
bool Build(
	const WORLD_SEQUENCE_TEMPLATE& source,
	const WORLD_OBJECT_TRAVEL_DRAFT& edit,
	WORLD_SEQUENCE_TEMPLATE& output,
	string& status);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
// edit의 값을 출력 참조 output로 옮긴다.
bool Read(const WORLD_SEQUENCE_TEMPLATE& sequence, bool convert, WORLD_OBJECT_TRAVEL_DRAFT& output, string& status);

// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
// candidate의 값을 출력 참조 output로 옮긴다.
bool ApplyRadialOffset(
	const WORLD_SEQUENCE_OBJECT_MOTION& source, float delta, WORLD_SEQUENCE_OBJECT_MOTION& output, string& status);
NS_END

// 원본과 임시 파일 경로·교체 전 상태는 저장 트랜잭션이 끝날 때까지 행 하나에 보관한다.
// WorldObjectTool.cpp의 CWorldObjectTool::Save_Source에서 after·before 필드에 값을 기록한다.
// WorldObjectTool.cpp의 CWorldObjectTool::Save_Source에서 path·rollbackPath 값을 읽는다.
struct LinkedAuthoringWrite
{
	std::filesystem::path path;
	std::filesystem::path stagedPath;
	std::filesystem::path rollbackPath;
	string before;
	string after;
	bool committed = false;
};

// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source (path에 write.stagedPath 전달)
bool WriteAuthoringStage(const std::filesystem::path& path, const string& bytes, string& status);

// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
bool CommitAuthoringWrites(vector<LinkedAuthoringWrite>& writes, bool& preserveRecovery, string& status);

// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
bool SynchronizeEmissionReferences(
	Client::KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const Client::CWorldSequenceDocument& previous,
	const Client::CWorldSequenceDocument& edited,
	const map<string, vector<uint32_t>>& provenance,
	const set<string>& editedMotions,
	bool& hasReferences,
	string& status);

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Insert_CompositionEffects
bool ResolveTransferredEffectDuration(
	const string& resourceKind, const string& resourceId, uint32_t& durationMs, string& status);
NS_END
